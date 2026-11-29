/* Live numbers the renderer publishes for the dashboard's status panel. */
#ifndef VIS_STATUS_H
#define VIS_STATUS_H

#include <pthread.h>

typedef struct {
    pthread_mutex_t lock;
    float fps;
    float cpu;          /* % of one core used by this process */
    float frame_ms;     /* CPU time spent preparing a frame */
    float temp_c;       /* SoC temperature, -1 if unknown */
    double started;     /* wall-clock start time */
    int audio_ok;
    long dropped;       /* audio samples dropped */
    int fb_w, fb_h;
} vis_status;

#endif
