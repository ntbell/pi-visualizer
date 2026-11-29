#include "media/mp4probe.h"

#include <stdio.h>
#include <string.h>

#include "minimp4.h"

static int read_cb(int64_t offset, void *buffer, size_t size, void *token)
{
    FILE *f = token;
    if (fseeko(f, (off_t)offset, SEEK_SET) != 0) return 1;
    return fread(buffer, 1, size, f) == size ? 0 : 1;
}

int mp4_probe(const char *path, mp4_info *out)
{
    memset(out, 0, sizeof *out);
    out->track = -1;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseeko(f, 0, SEEK_END);
    int64_t size = ftello(f);
    MP4D_demux_t mp4;
    memset(&mp4, 0, sizeof mp4);
    if (size <= 0 || !MP4D_open(&mp4, read_cb, f, size)) {
        fclose(f);
        return -1;
    }
    for (unsigned t = 0; t < mp4.track_count; t++) {
        MP4D_track_t *tr = &mp4.track[t];
        if (tr->handler_type != MP4D_HANDLER_TYPE_VIDE) continue;
        out->track = (int)t;
        out->is_h264 = tr->object_type_indication == MP4_OBJECT_TYPE_AVC;
        out->width = (int)tr->SampleDescription.video.width;
        out->height = (int)tr->SampleDescription.video.height;
        out->samples = tr->sample_count;
        double dur = tr->timescale ? ((double)tr->duration_hi * 4294967296.0 + tr->duration_lo) / tr->timescale : 0;
        out->duration = dur;
        out->fps = dur > 0 ? tr->sample_count / dur : 0;
        break;
    }
    MP4D_close(&mp4);
    fclose(f);
    return out->track >= 0 ? 0 : -1;
}
