/* Quick MP4 inspection with minimp4: is it H.264, what size and frame rate. */
#ifndef VIS_MP4PROBE_H
#define VIS_MP4PROBE_H

typedef struct {
    int is_h264;
    int width, height;
    double fps;
    double duration;
    int track;          /* index of the video track */
    unsigned samples;
} mp4_info;

/* 0 if the file parsed as MP4 with a video track. */
int mp4_probe(const char *path, mp4_info *out);

#endif
