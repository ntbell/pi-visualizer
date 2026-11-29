/* Looping video playback into a GL texture.
 *   Pi  (video_v4l2.c):   minimp4 demux -> V4L2 hardware H.264 decoder -> dmabuf ->
 *                         EGLImage, sampled as GL_TEXTURE_EXTERNAL_OES (zero copy).
 *   Mac (video_ffmpeg.c): dev only; ffmpeg decodes to RGB through a pipe. */
#ifndef VIS_VIDEO_H
#define VIS_VIDEO_H

#include "render/gl.h"

typedef struct video video;

video *video_open(const char *path);
/* Advance the playback clock by dt*speed and return the texture holding the
 * current frame (0 until the first frame is ready). *external is set when the
 * texture must be sampled with samplerExternalOES. Render thread only. */
GLuint video_frame(video *v, float dt, float speed, int *w, int *h, int *external);
void   video_close(video *v);

#endif
