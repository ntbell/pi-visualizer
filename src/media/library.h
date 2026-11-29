/* Media library: uploaded images and videos under <data>/media/<id>/.
 *
 *   meta.json   name, kind, status, size, duration, error
 *   src.<ext>   the upload, removed after processing
 *   image.jpg   normalized image (long edge <= render size)
 *   video.mp4   H.264 MP4 <= 1080p30 (kept as uploaded when already suitable)
 *   thumb.jpg   320 px preview
 *
 * Processing runs on one background thread; ffmpeg is spawned at nice 19 only
 * for video conversion and thumbnails, never for playback. No GL here. */
#ifndef VIS_LIBRARY_H
#define VIS_LIBRARY_H

#include <stddef.h>

#include "config/config.h"

typedef enum { MK_IMAGE = 1, MK_VIDEO = 2 } media_kind;
typedef enum { MS_READY, MS_PROCESSING, MS_FAILED } media_status;

typedef struct {
    char id[MEDIA_ID_MAX];
    char name[128];             /* original file name, for display */
    media_kind kind;
    media_status status;
    float progress;             /* 0..1 while processing */
    int width, height;
    double duration;            /* seconds, videos */
    long long bytes;
    char error[160];
} media_item;

#define MEDIA_MAX_ITEMS 512

typedef struct media_lib media_lib;

media_lib *media_open(const char *data_dir, int max_edge);
void       media_close(media_lib *m);

int  media_list(media_lib *m, media_item *out, int max);
int  media_get(media_lib *m, const char *id, media_item *out);      /* 0 if found */
/* Path of the playable file (image.jpg / video.mp4) if the item is ready. */
int  media_file_path(media_lib *m, const char *id, char *out, size_t n);
int  media_thumb_path(media_lib *m, const char *id, char *out, size_t n);

/* Upload: begin -> caller writes the body to *tmp_path -> commit (or abort).
 * Returns 0, or -1 with *err set (unsupported type, no space, too many items). */
int  media_upload_begin(media_lib *m, const char *orig_name, long long size,
                        char id_out[MEDIA_ID_MAX], char *tmp_path, size_t n, const char **err);
int  media_upload_commit(media_lib *m, const char *id);
void media_upload_abort(media_lib *m, const char *id);
int  media_delete(media_lib *m, const char *id);

/* Exposed for tests. */
media_kind media_kind_for_name(const char *name);

#endif
