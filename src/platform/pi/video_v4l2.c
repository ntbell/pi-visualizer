/* Pi video: hardware H.264 decoding with zero copies.
 *
 *   MP4 (minimp4) -> length-prefixed NALs -> Annex B -> V4L2 stateful decoder
 *   (bcm2835-codec, /dev/video10) -> NV12 capture buffers exported as dmabuf
 *   -> EGLImage -> GL_TEXTURE_EXTERNAL_OES, sampled directly by the effect shader.
 *
 * The decoder's limited capture buffers provide back-pressure: we feed input
 * as long as it accepts it and take decoded frames as playback time advances.
 * Looping restarts at sample 0 with SPS/PPS re-sent before the IDR frame.
 * Not hardware-tested yet; see PLAN.md milestone 8. */
#include "media/video.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2ext.h>
#include <drm_fourcc.h>
#include <linux/videodev2.h>

#include "minimp4.h"
#include "platform/pi/pi.h"

#define N_OUT 4
#define N_CAP 6
#define OUT_SIZE (1024 * 1024)

typedef struct { void *ptr; size_t len; int queued; } out_buf;
typedef struct { int dmabuf; EGLImageKHR img; GLuint tex; } cap_buf;

struct video {
    FILE *f;
    MP4D_demux_t mp4;
    int track;
    unsigned nsamples, sample;
    double fps;
    int nal_len;                    /* bytes in each NAL length prefix */
    uint8_t header[1024];           /* SPS+PPS in Annex B form */
    size_t header_len;
    uint8_t *tmp;                   /* sample read buffer */
    size_t tmp_cap;

    int fd;
    out_buf out[N_OUT];
    cap_buf cap[N_CAP];
    int ncap;
    int streaming_cap;
    int w, h;                       /* visible size */
    int held;                       /* capture buffer currently shown, -1 none */
    double clock;
    long shown;
    int broken;
};

static PFNEGLCREATEIMAGEKHRPROC p_create_image;
static PFNEGLDESTROYIMAGEKHRPROC p_destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC p_image_target;

static int xioctl(int fd, unsigned long req, void *arg)
{
    int r;
    do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR);
    return r;
}

static int read_cb(int64_t offset, void *buffer, size_t size, void *token)
{
    FILE *f = token;
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return 1;
    return fread(buffer, 1, size, f) == size ? 0 : 1;
}

static int open_decoder(void)
{
    for (int i = 0; i < 64; i++) {
        char path[32];
        snprintf(path, sizeof path, "/dev/video%d", i);
        int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        struct v4l2_capability cap;
        memset(&cap, 0, sizeof cap);
        if (xioctl(fd, VIDIOC_QUERYCAP, &cap) == 0 && strstr((const char *)cap.card, "decode") &&
            (cap.device_caps & V4L2_CAP_VIDEO_M2M_MPLANE)) {
            struct v4l2_fmtdesc d;
            for (unsigned k = 0;; k++) {
                memset(&d, 0, sizeof d);
                d.index = k;
                d.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
                if (xioctl(fd, VIDIOC_ENUM_FMT, &d) != 0) break;
                if (d.pixelformat == V4L2_PIX_FMT_H264) {
                    fprintf(stderr, "video: decoder %s (%s)\n", path, cap.card);
                    return fd;
                }
            }
        }
        close(fd);
    }
    return -1;
}

/* Copy one MP4 sample into an OUTPUT buffer as Annex B, SPS/PPS first on sync samples. */
static int fill_sample(video *v, uint8_t *dst, size_t cap, size_t *used)
{
    unsigned bytes = 0, dts, pts, dur;
    int sync = 0;
    MP4D_file_offset_t off = MP4D_frame_offset(&v->mp4, (unsigned)v->track, v->sample, &bytes, &dts, &pts, &dur, &sync);
    if (!bytes) return -1;
    if (bytes > v->tmp_cap) {
        uint8_t *n = realloc(v->tmp, bytes);
        if (!n) return -1;
        v->tmp = n;
        v->tmp_cap = bytes;
    }
    if (read_cb((int64_t)off, v->tmp, bytes, v->f) != 0) return -1;

    size_t o = 0;
    if ((sync || v->sample == 0) && v->header_len < cap) {
        memcpy(dst, v->header, v->header_len);
        o = v->header_len;
    }
    size_t i = 0;
    while (i + (size_t)v->nal_len <= bytes) {
        size_t n = 0;
        for (int k = 0; k < v->nal_len; k++) n = (n << 8) | v->tmp[i + k];
        i += (size_t)v->nal_len;
        if (n > bytes - i || o + 4 + n > cap) break;
        dst[o++] = 0; dst[o++] = 0; dst[o++] = 0; dst[o++] = 1;
        memcpy(dst + o, v->tmp + i, n);
        o += n;
        i += n;
    }
    *used = o;
    return 0;
}

/* Reclaim finished input buffers and queue as many new samples as fit. */
static void feed(video *v)
{
    struct v4l2_buffer b;
    struct v4l2_plane pl[1];
    for (;;) {
        memset(&b, 0, sizeof b);
        memset(pl, 0, sizeof pl);
        b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(v->fd, VIDIOC_DQBUF, &b) != 0) break;
        v->out[b.index].queued = 0;
    }
    for (int i = 0; i < N_OUT; i++) {
        if (v->out[i].queued) continue;
        size_t used = 0;
        if (fill_sample(v, v->out[i].ptr, v->out[i].len, &used) != 0 || used == 0) {
            v->broken = 1;
            return;
        }
        memset(&b, 0, sizeof b);
        memset(pl, 0, sizeof pl);
        b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = (unsigned)i;
        b.m.planes = pl;
        b.length = 1;
        pl[0].bytesused = (unsigned)used;
        b.timestamp.tv_sec = v->sample / 1000000;
        b.timestamp.tv_usec = v->sample % 1000000;
        if (xioctl(v->fd, VIDIOC_QBUF, &b) != 0) {
            fprintf(stderr, "video: queue input failed: %s\n", strerror(errno));
            v->broken = 1;
            return;
        }
        v->out[i].queued = 1;
        v->sample = (v->sample + 1) % v->nsamples;    /* loop */
    }
}

static int queue_capture(video *v, int idx)
{
    struct v4l2_buffer b;
    struct v4l2_plane pl[1];
    memset(&b, 0, sizeof b);
    memset(pl, 0, sizeof pl);
    b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = (unsigned)idx;
    b.m.planes = pl;
    b.length = 1;
    return xioctl(v->fd, VIDIOC_QBUF, &b);
}

/* After the decoder reports the stream format: allocate capture buffers,
 * export them as dmabufs and wrap each in an EGLImage + external texture. */
static int setup_capture(video *v)
{
    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (xioctl(v->fd, VIDIOC_G_FMT, &fmt) != 0) return -1;
    fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_NV12;
    if (xioctl(v->fd, VIDIOC_S_FMT, &fmt) != 0 || fmt.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_NV12) {
        fprintf(stderr, "video: decoder won't output NV12\n");
        return -1;
    }
    int coded_h = (int)fmt.fmt.pix_mp.height;
    int stride = (int)fmt.fmt.pix_mp.plane_fmt[0].bytesperline;
    v->w = (int)fmt.fmt.pix_mp.width;
    v->h = coded_h;
    struct v4l2_selection sel;
    memset(&sel, 0, sizeof sel);
    sel.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    sel.target = V4L2_SEL_TGT_COMPOSE;
    if (xioctl(v->fd, VIDIOC_G_SELECTION, &sel) == 0 && sel.r.width > 0) {
        v->w = (int)sel.r.width;      /* e.g. 1080 visible of 1088 coded */
        v->h = (int)sel.r.height;
    }

    struct v4l2_requestbuffers rb;
    memset(&rb, 0, sizeof rb);
    rb.count = N_CAP;
    rb.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    rb.memory = V4L2_MEMORY_MMAP;
    if (xioctl(v->fd, VIDIOC_REQBUFS, &rb) != 0 || rb.count == 0) return -1;
    v->ncap = rb.count > N_CAP ? N_CAP : (int)rb.count;

    EGLDisplay dpy = pi_egl_display();
    for (int i = 0; i < v->ncap; i++) {
        struct v4l2_exportbuffer ex;
        memset(&ex, 0, sizeof ex);
        ex.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        ex.index = (unsigned)i;
        ex.plane = 0;
        ex.flags = O_RDONLY | O_CLOEXEC;
        if (xioctl(v->fd, VIDIOC_EXPBUF, &ex) != 0) {
            fprintf(stderr, "video: dmabuf export failed: %s\n", strerror(errno));
            return -1;
        }
        v->cap[i].dmabuf = ex.fd;
        EGLint attrs[] = {
            EGL_WIDTH, v->w, EGL_HEIGHT, v->h,
            EGL_LINUX_DRM_FOURCC_EXT, DRM_FORMAT_NV12,
            EGL_DMA_BUF_PLANE0_FD_EXT, ex.fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, 0, EGL_DMA_BUF_PLANE0_PITCH_EXT, stride,
            EGL_DMA_BUF_PLANE1_FD_EXT, ex.fd, EGL_DMA_BUF_PLANE1_OFFSET_EXT, stride * coded_h,
            EGL_DMA_BUF_PLANE1_PITCH_EXT, stride,
            EGL_YUV_COLOR_SPACE_HINT_EXT, EGL_ITU_REC709_EXT,
            EGL_SAMPLE_RANGE_HINT_EXT, EGL_YUV_NARROW_RANGE_EXT,
            EGL_NONE,
        };
        v->cap[i].img = p_create_image(dpy, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
        if (v->cap[i].img == EGL_NO_IMAGE_KHR) {
            fprintf(stderr, "video: EGLImage import failed (0x%x)\n", eglGetError());
            return -1;
        }
        glGenTextures(1, &v->cap[i].tex);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, v->cap[i].tex);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        p_image_target(GL_TEXTURE_EXTERNAL_OES, (GLeglImageOES)v->cap[i].img);
        if (queue_capture(v, i) != 0) return -1;
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    if (xioctl(v->fd, VIDIOC_STREAMON, &type) != 0) return -1;
    v->streaming_cap = 1;
    fprintf(stderr, "video: decoding %dx%d NV12 into %d zero-copy buffers\n", v->w, v->h, v->ncap);
    return 0;
}

static void handle_events(video *v)
{
    struct v4l2_event ev;
    while (xioctl(v->fd, VIDIOC_DQEVENT, &ev) == 0) {
        if (ev.type == V4L2_EVENT_SOURCE_CHANGE && !v->streaming_cap) {
            if (setup_capture(v) != 0) {
                fprintf(stderr, "video: capture setup failed\n");
                v->broken = 1;
            }
        }
    }
}

video *video_open(const char *path)
{
    if (!p_create_image) {
        p_create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
        p_destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
        p_image_target = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
        if (!p_create_image || !p_destroy_image || !p_image_target) {
            fprintf(stderr, "video: EGL image extensions missing\n");
            return NULL;
        }
    }
    video *v = calloc(1, sizeof *v);
    if (!v) return NULL;
    v->fd = -1;
    v->held = -1;
    v->track = -1;
    v->f = fopen(path, "rb");
    if (!v->f) goto fail;
    fseeko(v->f, 0, SEEK_END);
    int64_t size = ftello(v->f);
    if (!MP4D_open(&v->mp4, read_cb, v->f, size)) goto fail;
    for (unsigned t = 0; t < v->mp4.track_count; t++) {
        MP4D_track_t *tr = &v->mp4.track[t];
        if (tr->handler_type == MP4D_HANDLER_TYPE_VIDE && tr->object_type_indication == MP4_OBJECT_TYPE_AVC) {
            v->track = (int)t;
            v->nsamples = tr->sample_count;
            double dur = tr->timescale ? ((double)tr->duration_hi * 4294967296.0 + tr->duration_lo) / tr->timescale : 0;
            v->fps = dur > 0 ? tr->sample_count / dur : 30;
            v->nal_len = tr->CodecDescription.avc1.lengthSizeMinusOne + 1;
            if (v->nal_len < 1 || v->nal_len > 4) v->nal_len = 4;
            break;
        }
    }
    if (v->track < 0 || v->nsamples == 0) {
        fprintf(stderr, "video: %s has no H.264 track\n", path);
        goto fail;
    }
    /* SPS and PPS become an Annex B header sent before every sync frame. */
    for (int k = 0;; k++) {
        int n = 0;
        const uint8_t *sps = MP4D_read_sps(&v->mp4, (unsigned)v->track, k, &n);
        if (!sps || v->header_len + 4 + (size_t)n > sizeof v->header) break;
        memcpy(v->header + v->header_len, "\0\0\0\1", 4);
        memcpy(v->header + v->header_len + 4, sps, (size_t)n);
        v->header_len += 4 + (size_t)n;
    }
    for (int k = 0;; k++) {
        int n = 0;
        const uint8_t *pps = MP4D_read_pps(&v->mp4, (unsigned)v->track, k, &n);
        if (!pps || v->header_len + 4 + (size_t)n > sizeof v->header) break;
        memcpy(v->header + v->header_len, "\0\0\0\1", 4);
        memcpy(v->header + v->header_len + 4, pps, (size_t)n);
        v->header_len += 4 + (size_t)n;
    }

    v->fd = open_decoder();
    if (v->fd < 0) {
        fprintf(stderr, "video: no V4L2 H.264 decoder found\n");
        goto fail;
    }
    MP4D_track_t *tr = &v->mp4.track[v->track];
    struct v4l2_format fmt;
    memset(&fmt, 0, sizeof fmt);
    fmt.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    fmt.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_H264;
    fmt.fmt.pix_mp.width = tr->SampleDescription.video.width;
    fmt.fmt.pix_mp.height = tr->SampleDescription.video.height;
    fmt.fmt.pix_mp.num_planes = 1;
    fmt.fmt.pix_mp.plane_fmt[0].sizeimage = OUT_SIZE;
    if (xioctl(v->fd, VIDIOC_S_FMT, &fmt) != 0) goto fail;

    struct v4l2_requestbuffers rb;
    memset(&rb, 0, sizeof rb);
    rb.count = N_OUT;
    rb.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    rb.memory = V4L2_MEMORY_MMAP;
    if (xioctl(v->fd, VIDIOC_REQBUFS, &rb) != 0 || rb.count < N_OUT) goto fail;
    for (int i = 0; i < N_OUT; i++) {
        struct v4l2_buffer b;
        struct v4l2_plane pl[1];
        memset(&b, 0, sizeof b);
        memset(pl, 0, sizeof pl);
        b.type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.index = (unsigned)i;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(v->fd, VIDIOC_QUERYBUF, &b) != 0) goto fail;
        v->out[i].len = pl[0].length;
        v->out[i].ptr = mmap(NULL, pl[0].length, PROT_READ | PROT_WRITE, MAP_SHARED, v->fd, pl[0].m.mem_offset);
        if (v->out[i].ptr == MAP_FAILED) {
            v->out[i].ptr = NULL;
            goto fail;
        }
    }
    struct v4l2_event_subscription sub;
    memset(&sub, 0, sizeof sub);
    sub.type = V4L2_EVENT_SOURCE_CHANGE;
    xioctl(v->fd, VIDIOC_SUBSCRIBE_EVENT, &sub);
    int type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
    if (xioctl(v->fd, VIDIOC_STREAMON, &type) != 0) goto fail;
    feed(v);
    fprintf(stderr, "video: %s, %u frames @ %.2f fps (hardware decode)\n", path, v->nsamples, v->fps);
    return v;

fail:
    fprintf(stderr, "video: cannot play %s\n", path);
    video_close(v);
    return NULL;
}

GLuint video_frame(video *v, float dt, float speed, int *w, int *h, int *external)
{
    *external = 1;
    *w = v->w;
    *h = v->h;
    if (v->broken) return v->held >= 0 ? v->cap[v->held].tex : 0;

    handle_events(v);
    feed(v);
    if (!v->streaming_cap) return 0;

    v->clock += dt * speed;
    long due = (long)(v->clock * v->fps);
    while (v->shown < due) {
        struct v4l2_buffer b;
        struct v4l2_plane pl[1];
        memset(&b, 0, sizeof b);
        memset(pl, 0, sizeof pl);
        b.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        b.memory = V4L2_MEMORY_MMAP;
        b.m.planes = pl;
        b.length = 1;
        if (xioctl(v->fd, VIDIOC_DQBUF, &b) != 0) break;    /* not decoded yet */
        if (v->held >= 0) queue_capture(v, v->held);         /* give the old frame back */
        v->held = (int)b.index;
        v->shown++;
    }
    if (v->shown < due - (long)(2 * v->fps))
        v->shown = due;     /* fell far behind: don't try to catch up */
    *w = v->w;
    *h = v->h;
    return v->held >= 0 ? v->cap[v->held].tex : 0;
}

void video_close(video *v)
{
    if (!v) return;
    if (v->fd >= 0) {
        int type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
        xioctl(v->fd, VIDIOC_STREAMOFF, &type);
        type = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE;
        xioctl(v->fd, VIDIOC_STREAMOFF, &type);
    }
    EGLDisplay dpy = pi_egl_display();
    for (int i = 0; i < v->ncap; i++) {
        if (v->cap[i].tex) glDeleteTextures(1, &v->cap[i].tex);
        if (v->cap[i].img && p_destroy_image) p_destroy_image(dpy, v->cap[i].img);
        if (v->cap[i].dmabuf > 0) close(v->cap[i].dmabuf);
    }
    for (int i = 0; i < N_OUT; i++)
        if (v->out[i].ptr) munmap(v->out[i].ptr, v->out[i].len);
    if (v->fd >= 0) close(v->fd);
    if (v->track >= 0 || v->mp4.track) MP4D_close(&v->mp4);
    if (v->f) fclose(v->f);
    free(v->tmp);
    free(v);
}
