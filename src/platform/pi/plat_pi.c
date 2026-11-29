/* Pi display: DRM/KMS + GBM + EGL + OpenGL ES 2, no desktop.
 *
 * Picks the configured connector (e.g. HDMI-A-1) and the exact configured mode
 * (1920x1080@60 by default), renders into a GBM surface and page-flips on
 * vblank. On exit the original CRTC is restored so the console comes back.
 * Not hardware-tested yet; see PLAN.md milestone 3. */
#include "platform/platform.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <gbm.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include "platform/pi/pi.h"
#include "render/gl.h"

#ifndef EGL_PLATFORM_GBM_KHR
#define EGL_PLATFORM_GBM_KHR 0x31D7
#endif

static struct {
    int fd;
    drmModeModeInfo mode;
    uint32_t conn_id, crtc_id;
    int crtc_index;
    drmModeCrtc *saved_crtc;
    struct gbm_device *gbm;
    struct gbm_surface *gs;
    EGLDisplay dpy;
    EGLContext ctx;
    EGLSurface surf;
    struct gbm_bo *prev_bo;
    int flipped_once;
    int interval;
} K = { .fd = -1, .interval = 1 };

EGLDisplay pi_egl_display(void) { return K.dpy; }

static const char *conn_type_name(uint32_t t)
{
    switch (t) {
    case DRM_MODE_CONNECTOR_HDMIA: return "HDMI-A";
    case DRM_MODE_CONNECTOR_HDMIB: return "HDMI-B";
    case DRM_MODE_CONNECTOR_DSI: return "DSI";
    case DRM_MODE_CONNECTOR_Composite: return "Composite";
    case DRM_MODE_CONNECTOR_DPI: return "DPI";
    case DRM_MODE_CONNECTOR_VGA: return "VGA";
    case DRM_MODE_CONNECTOR_DisplayPort: return "DP";
    default: return "Unknown";
    }
}

/* Prefer the CRTC already driving the connector; otherwise the first one its
 * encoders can use. */
static int find_crtc(drmModeRes *res, drmModeConnector *conn)
{
    if (conn->encoder_id) {
        drmModeEncoder *enc = drmModeGetEncoder(K.fd, conn->encoder_id);
        if (enc && enc->crtc_id) {
            for (int c = 0; c < res->count_crtcs; c++)
                if (res->crtcs[c] == enc->crtc_id) {
                    K.crtc_id = enc->crtc_id;
                    K.crtc_index = c;
                    drmModeFreeEncoder(enc);
                    return 0;
                }
        }
        if (enc) drmModeFreeEncoder(enc);
    }
    for (int e = 0; e < conn->count_encoders; e++) {
        drmModeEncoder *enc = drmModeGetEncoder(K.fd, conn->encoders[e]);
        if (!enc) continue;
        for (int c = 0; c < res->count_crtcs; c++) {
            if (enc->possible_crtcs & (1u << c)) {
                K.crtc_id = res->crtcs[c];
                K.crtc_index = c;
                drmModeFreeEncoder(enc);
                return 0;
            }
        }
        drmModeFreeEncoder(enc);
    }
    return -1;
}

/* Open the KMS card and choose connector, mode and CRTC. */
static int setup_drm(const plat_opts *o)
{
    for (int i = 0; i < 8 && K.fd < 0; i++) {
        char path[32];
        snprintf(path, sizeof path, "/dev/dri/card%d", i);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) continue;
        drmModeRes *res = drmModeGetResources(fd);
        if (!res || res->count_connectors == 0) {
            if (res) drmModeFreeResources(res);
            close(fd);
            continue;
        }
        K.fd = fd;
        drmModeConnector *pick = NULL, *fallback = NULL;
        for (int c = 0; c < res->count_connectors; c++) {
            drmModeConnector *conn = drmModeGetConnector(fd, res->connectors[c]);
            if (!conn) continue;
            char name[32];
            snprintf(name, sizeof name, "%s-%u", conn_type_name(conn->connector_type), conn->connector_type_id);
            if (!pick && o->connector && strcmp(name, o->connector) == 0) {
                pick = conn;
                continue;
            }
            if (!fallback && conn->connection == DRM_MODE_CONNECTED && conn->count_modes > 0) {
                fallback = conn;
                continue;
            }
            drmModeFreeConnector(conn);
        }
        if (!pick) {
            pick = fallback;
            fallback = NULL;
            if (pick)
                fprintf(stderr, "video: connector %s not found, using %s-%u\n", o->connector ? o->connector : "(none)",
                        conn_type_name(pick->connector_type), pick->connector_type_id);
        }
        if (fallback) drmModeFreeConnector(fallback);
        if (!pick || pick->count_modes == 0) {
            fprintf(stderr, "video: no usable display on %s (is the panel connected? see video= in cmdline.txt)\n", path);
            if (pick) drmModeFreeConnector(pick);
            drmModeFreeResources(res);
            close(fd);
            K.fd = -1;
            continue;
        }

        /* The panel's mode is fixed by config: exact size and refresh, no auto-pick. */
        int found = -1;
        for (int m = 0; m < pick->count_modes; m++) {
            drmModeModeInfo *mi = &pick->modes[m];
            if (mi->hdisplay == o->width && mi->vdisplay == o->height &&
                (o->refresh_hz <= 0 || (int)mi->vrefresh == o->refresh_hz)) {
                found = m;
                break;
            }
        }
        if (found < 0) {
            found = 0;
            fprintf(stderr, "video: %dx%d@%d not offered by the panel; using %dx%d@%d\n", o->width, o->height,
                    o->refresh_hz, pick->modes[0].hdisplay, pick->modes[0].vdisplay, pick->modes[0].vrefresh);
        }
        K.mode = pick->modes[found];
        K.conn_id = pick->connector_id;
        int crc = find_crtc(res, pick);
        drmModeFreeConnector(pick);
        drmModeFreeResources(res);
        if (crc != 0) {
            fprintf(stderr, "video: no CRTC for the connector\n");
            close(fd);
            K.fd = -1;
            return -1;
        }
        K.saved_crtc = drmModeGetCrtc(fd, K.crtc_id);
        fprintf(stderr, "video: %s %dx%d@%d\n", path, K.mode.hdisplay, K.mode.vdisplay, K.mode.vrefresh);
    }
    return K.fd >= 0 ? 0 : -1;
}

static int setup_egl(void)
{
    K.gbm = gbm_create_device(K.fd);
    if (!K.gbm) return -1;
    K.gs = gbm_surface_create(K.gbm, K.mode.hdisplay, K.mode.vdisplay, GBM_FORMAT_XRGB8888,
                              GBM_BO_USE_SCANOUT | GBM_BO_USE_RENDERING);
    if (!K.gs) {
        fprintf(stderr, "video: gbm_surface_create failed\n");
        return -1;
    }

    PFNEGLGETPLATFORMDISPLAYEXTPROC get_platform_display =
        (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    K.dpy = get_platform_display ? get_platform_display(EGL_PLATFORM_GBM_KHR, K.gbm, NULL)
                                 : eglGetDisplay((EGLNativeDisplayType)K.gbm);
    EGLint major, minor;
    if (K.dpy == EGL_NO_DISPLAY || !eglInitialize(K.dpy, &major, &minor)) {
        fprintf(stderr, "video: EGL init failed\n");
        return -1;
    }
    eglBindAPI(EGL_OPENGL_ES_API);

    static const EGLint attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 0, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE,
    };
    EGLint n = 0;
    eglChooseConfig(K.dpy, attrs, NULL, 0, &n);
    EGLConfig *cfgs = calloc((size_t)(n > 0 ? n : 1), sizeof *cfgs);
    eglChooseConfig(K.dpy, attrs, cfgs, n, &n);
    EGLConfig cfg = NULL;
    for (int i = 0; i < n; i++) {
        EGLint id;
        if (eglGetConfigAttrib(K.dpy, cfgs[i], EGL_NATIVE_VISUAL_ID, &id) && id == GBM_FORMAT_XRGB8888) {
            cfg = cfgs[i];
            break;
        }
    }
    free(cfgs);
    if (!cfg) {
        fprintf(stderr, "video: no EGL config matches XRGB8888\n");
        return -1;
    }
    static const EGLint ctx_attrs[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    K.ctx = eglCreateContext(K.dpy, cfg, EGL_NO_CONTEXT, ctx_attrs);
    K.surf = eglCreateWindowSurface(K.dpy, cfg, (EGLNativeWindowType)K.gs, NULL);
    if (K.ctx == EGL_NO_CONTEXT || K.surf == EGL_NO_SURFACE ||
        !eglMakeCurrent(K.dpy, K.surf, K.surf, K.ctx)) {
        fprintf(stderr, "video: EGL context/surface failed\n");
        return -1;
    }
    fprintf(stderr, "video: EGL %d.%d, %s / %s\n", major, minor,
            (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
    return 0;
}

int plat_init(const plat_opts *opts, plat_surface *surf)
{
    if (setup_drm(opts) != 0 || setup_egl() != 0)
        return -1;
    surf->fb_width = K.mode.hdisplay;
    surf->fb_height = K.mode.vdisplay;
    return 0;
}

int plat_poll(void)
{
    return 1;   /* quit comes from SIGTERM/SIGINT (systemd) */
}

static void bo_destroy(struct gbm_bo *bo, void *data)
{
    uint32_t fb = (uint32_t)(uintptr_t)data;
    if (fb) drmModeRmFB(gbm_device_get_fd(gbm_bo_get_device(bo)), fb);
}

static uint32_t fb_for_bo(struct gbm_bo *bo)
{
    uint32_t fb = (uint32_t)(uintptr_t)gbm_bo_get_user_data(bo);
    if (fb) return fb;
    uint32_t w = gbm_bo_get_width(bo), h = gbm_bo_get_height(bo);
    uint32_t handles[4] = { gbm_bo_get_handle(bo).u32 };
    uint32_t strides[4] = { gbm_bo_get_stride(bo) };
    uint32_t offsets[4] = { 0 };
    if (drmModeAddFB2(K.fd, w, h, GBM_FORMAT_XRGB8888, handles, strides, offsets, &fb, 0) != 0) {
        fprintf(stderr, "video: drmModeAddFB2 failed: %s\n", strerror(errno));
        return 0;
    }
    gbm_bo_set_user_data(bo, (void *)(uintptr_t)fb, bo_destroy);
    return fb;
}

static void on_flip(int fd, unsigned seq, unsigned sec, unsigned usec, void *data)
{
    (void)fd; (void)seq; (void)sec; (void)usec;
    *(int *)data = 0;
}

static void wait_events(int *waiting)
{
    drmEventContext ev = { .version = 2, .page_flip_handler = on_flip };
    struct pollfd p = { .fd = K.fd, .events = POLLIN };
    while (*waiting) {
        int r = poll(&p, 1, 1000);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;           /* timeout: don't hang forever */
        drmHandleEvent(K.fd, &ev);
    }
}

void plat_present(plat_surface *surf)
{
    eglSwapBuffers(K.dpy, K.surf);
    struct gbm_bo *bo = gbm_surface_lock_front_buffer(K.gs);
    if (!bo) return;
    uint32_t fb = fb_for_bo(bo);
    if (!K.flipped_once) {
        if (drmModeSetCrtc(K.fd, K.crtc_id, fb, 0, 0, &K.conn_id, 1, &K.mode) != 0)
            fprintf(stderr, "video: drmModeSetCrtc failed: %s\n", strerror(errno));
        K.flipped_once = 1;
    } else {
        int waiting = 1;
        if (drmModePageFlip(K.fd, K.crtc_id, fb, DRM_MODE_PAGE_FLIP_EVENT, &waiting) == 0)
            wait_events(&waiting);
        /* 30 fps: hold the frame for one more refresh. */
        for (int extra = 1; extra < K.interval; extra++) {
            drmVBlank vbl;
            memset(&vbl, 0, sizeof vbl);
            vbl.request.type = DRM_VBLANK_RELATIVE;
            if (K.crtc_index == 1) vbl.request.type |= DRM_VBLANK_SECONDARY;
            else if (K.crtc_index > 1)
                vbl.request.type |= (K.crtc_index << DRM_VBLANK_HIGH_CRTC_SHIFT) & DRM_VBLANK_HIGH_CRTC_MASK;
            vbl.request.sequence = 1;
            drmWaitVBlank(K.fd, &vbl);
        }
    }
    if (K.prev_bo) gbm_surface_release_buffer(K.gs, K.prev_bo);
    K.prev_bo = bo;
    surf->fb_width = K.mode.hdisplay;
    surf->fb_height = K.mode.vdisplay;
}

void plat_set_frame_interval(int vblanks)
{
    K.interval = vblanks < 1 ? 1 : vblanks;
}

double plat_now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

void plat_shutdown(void)
{
    if (K.saved_crtc) {
        drmModeSetCrtc(K.fd, K.saved_crtc->crtc_id, K.saved_crtc->buffer_id, K.saved_crtc->x, K.saved_crtc->y,
                       &K.conn_id, 1, &K.saved_crtc->mode);
        drmModeFreeCrtc(K.saved_crtc);
        K.saved_crtc = NULL;
    }
    if (K.dpy != EGL_NO_DISPLAY && K.dpy) {
        eglMakeCurrent(K.dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (K.surf) eglDestroySurface(K.dpy, K.surf);
        if (K.ctx) eglDestroyContext(K.dpy, K.ctx);
        eglTerminate(K.dpy);
    }
    if (K.prev_bo) gbm_surface_release_buffer(K.gs, K.prev_bo);
    if (K.gs) gbm_surface_destroy(K.gs);
    if (K.gbm) gbm_device_destroy(K.gbm);
    if (K.fd >= 0) close(K.fd);
    K.fd = -1;
}
