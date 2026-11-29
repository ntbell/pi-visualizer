/* Platform layer: everything that differs between the Pi and the Mac dev build.
 *
 * Pi  (src/platform/pi/):  DRM/KMS + GBM + EGL + GLES2, ALSA capture, V4L2 video.
 * Mac (src/platform/mac/): GLFW + OpenGL 2.1, miniaudio mic/file input. Dev only.
 *
 * Everything outside src/platform/ is shared and must not include platform headers.
 */
#ifndef VIS_PLATFORM_H
#define VIS_PLATFORM_H

#include "audio/ring.h"

typedef struct {
    int width, height;          /* panel mode on the Pi; window size on the Mac */
    int refresh_hz;             /* Pi only */
    const char *connector;      /* Pi only, e.g. "HDMI-A-1" */
    const char *audio_file;     /* Mac only: play this file and analyze it instead of the mic */
    int mute;                   /* Mac only: analyze the file without playing it aloud */
    const char *audio_device;   /* Pi: ALSA device name or "auto" */
    int audio_channel;          /* Pi: 0 = left I2S slot, 1 = right */
} plat_opts;

typedef struct {
    int fb_width, fb_height;    /* current drawable size in pixels */
} plat_surface;

/* Video / window. Return 0 on success. */
int    plat_init(const plat_opts *opts, plat_surface *surf);
int    plat_poll(void);                    /* 0 when the app should quit */
void   plat_present(plat_surface *surf);   /* swap on vblank, refresh surface size */
void   plat_set_frame_interval(int vblanks);  /* 1 = every refresh (60 fps), 2 = 30 fps */
double plat_now(void);                     /* monotonic seconds */
void   plat_shutdown(void);

/* Audio: deliver mono float samples at VIS_SAMPLE_RATE into `ring`. */
#define VIS_SAMPLE_RATE 48000
int    plat_audio_start(const plat_opts *opts, vis_ring *ring);
void   plat_audio_stop(void);

#endif
