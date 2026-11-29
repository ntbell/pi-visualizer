#include "media/library.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "cJSON.h"
#include "media/mp4probe.h"
#include "stb_image.h"
#include "stb_image_resize2.h"
#include "stb_image_write.h"

#ifdef __APPLE__
static const char *VIDEO_ENCODER = "h264_videotoolbox";
#else
static const char *VIDEO_ENCODER = "h264_v4l2m2m";   /* the Pi's hardware encoder */
#endif

#define THUMB_EDGE 320

struct media_lib {
    char dir[512];
    int max_edge;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    media_item items[MEDIA_MAX_ITEMS];
    int n;
    char queue[MEDIA_MAX_ITEMS][MEDIA_ID_MAX];
    int qn;
    char active[MEDIA_ID_MAX];      /* item being processed */
    pid_t active_pid;               /* its ffmpeg, if any */
    int cancel_active;
    int quit;
    pthread_t worker;
};

static const char *IMAGE_EXT[] = { "jpg", "jpeg", "png", "gif", "bmp", NULL };
static const char *VIDEO_EXT[] = { "mp4", "m4v", "mov", "mkv", "webm", "avi", NULL };

static int ext_in(const char *ext, const char **list)
{
    for (int i = 0; list[i]; i++)
        if (strcmp(ext, list[i]) == 0) return 1;
    return 0;
}

static void lower_ext(const char *name, char *ext, size_t n)
{
    const char *dot = strrchr(name, '.');
    ext[0] = 0;
    if (!dot || strlen(dot + 1) >= n) return;
    size_t i = 0;
    for (const char *p = dot + 1; *p; p++) ext[i++] = (char)tolower((unsigned char)*p);
    ext[i] = 0;
}

media_kind media_kind_for_name(const char *name)
{
    char ext[8];
    lower_ext(name, ext, sizeof ext);
    if (ext_in(ext, IMAGE_EXT)) return MK_IMAGE;
    if (ext_in(ext, VIDEO_EXT)) return MK_VIDEO;
    return 0;
}

static void item_dir(media_lib *m, const char *id, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", m->dir, id);
}

static media_item *find(media_lib *m, const char *id)
{
    for (int i = 0; i < m->n; i++)
        if (strcmp(m->items[i].id, id) == 0) return &m->items[i];
    return NULL;
}

/* ------------------------------------------------------------- metadata -- */

static const char *STATUS_IDS[] = { "ready", "processing", "failed" };

static void save_meta(media_lib *m, const media_item *it)
{
    char path[640], tmp[660];
    snprintf(path, sizeof path, "%s/%s/meta.json", m->dir, it->id);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "name", it->name);
    cJSON_AddStringToObject(j, "kind", it->kind == MK_VIDEO ? "video" : "image");
    cJSON_AddStringToObject(j, "status", STATUS_IDS[it->status]);
    cJSON_AddNumberToObject(j, "width", it->width);
    cJSON_AddNumberToObject(j, "height", it->height);
    cJSON_AddNumberToObject(j, "duration", it->duration);
    cJSON_AddNumberToObject(j, "bytes", (double)it->bytes);
    cJSON_AddStringToObject(j, "error", it->error);
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    FILE *f = fopen(tmp, "w");
    if (f && s) {
        fputs(s, f);
        fflush(f);
        fsync(fileno(f));
        fclose(f);
        rename(tmp, path);
    } else if (f) {
        fclose(f);
    }
    free(s);
}

static int load_meta(media_lib *m, const char *id, media_item *it)
{
    char path[640];
    snprintf(path, sizeof path, "%s/%s/meta.json", m->dir, id);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char buf[2048];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    cJSON *j = cJSON_Parse(buf);
    if (!j) return -1;
    memset(it, 0, sizeof *it);
    snprintf(it->id, sizeof it->id, "%s", id);
    const cJSON *v;
    if ((v = cJSON_GetObjectItem(j, "name")) && cJSON_IsString(v)) snprintf(it->name, sizeof it->name, "%s", v->valuestring);
    if ((v = cJSON_GetObjectItem(j, "kind")) && cJSON_IsString(v)) it->kind = strcmp(v->valuestring, "video") == 0 ? MK_VIDEO : MK_IMAGE;
    it->status = MS_FAILED;
    if ((v = cJSON_GetObjectItem(j, "status")) && cJSON_IsString(v))
        for (int s = 0; s < 3; s++)
            if (strcmp(v->valuestring, STATUS_IDS[s]) == 0) it->status = (media_status)s;
    if ((v = cJSON_GetObjectItem(j, "width"))) it->width = v->valueint;
    if ((v = cJSON_GetObjectItem(j, "height"))) it->height = v->valueint;
    if ((v = cJSON_GetObjectItem(j, "duration"))) it->duration = v->valuedouble;
    if ((v = cJSON_GetObjectItem(j, "bytes"))) it->bytes = (long long)v->valuedouble;
    if ((v = cJSON_GetObjectItem(j, "error")) && cJSON_IsString(v)) snprintf(it->error, sizeof it->error, "%s", v->valuestring);
    cJSON_Delete(j);
    return 0;
}

static void remove_dir(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char path[1024];
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' && (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0)))
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        unlink(path);
    }
    closedir(d);
    rmdir(dir);
}

/* Find src.<ext> in an item directory. */
static int find_src(media_lib *m, const char *id, char *out, size_t n)
{
    char dir[600];
    item_dir(m, id, dir, sizeof dir);
    DIR *d = opendir(dir);
    if (!d) return -1;
    struct dirent *e;
    int found = -1;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "src.", 4) == 0) {
            snprintf(out, n, "%s/%s", dir, e->d_name);
            found = 0;
            break;
        }
    }
    closedir(d);
    return found;
}

/* ---------------------------------------------------------------- ffmpeg -- */

/* Run a command at nice 19. If progress_total > 0, parse ffmpeg's
 * "-progress pipe:1" output and report fractions through set_progress. */
static int run_tool(media_lib *m, char *const argv[], double progress_total, media_item *it,
                    char *capture, size_t capture_n)
{
    int pfd[2];
    if (pipe(pfd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pfd[0]);
        close(pfd[1]);
        return -1;
    }
    if (pid == 0) {
        if (nice(19) == -1) { /* best effort */ }
        int devnull = open("/dev/null", O_RDWR);
        dup2(devnull, 0);
        dup2(pfd[1], 1);
        dup2(devnull, 2);
        close(pfd[0]);
        close(pfd[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(pfd[1]);
    pthread_mutex_lock(&m->lock);
    m->active_pid = pid;
    pthread_mutex_unlock(&m->lock);

    FILE *out = fdopen(pfd[0], "r");
    char line[256];
    size_t cap_len = 0;
    if (capture && capture_n) capture[0] = 0;
    while (out && fgets(line, sizeof line, out)) {
        if (capture && cap_len + strlen(line) < capture_n) {
            strcat(capture, line);
            cap_len += strlen(line);
        }
        long long us;
        if (progress_total > 0 && sscanf(line, "out_time_us=%lld", &us) == 1 && us >= 0) {
            float p = (float)(us / 1e6 / progress_total);
            pthread_mutex_lock(&m->lock);
            media_item *live = find(m, it->id);
            if (live) live->progress = p > 0.99f ? 0.99f : p;
            pthread_mutex_unlock(&m->lock);
        }
    }
    if (out) fclose(out);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    pthread_mutex_lock(&m->lock);
    m->active_pid = 0;
    pthread_mutex_unlock(&m->lock);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

/* ------------------------------------------------------------ processing -- */

static int write_jpeg_scaled(const char *path, const unsigned char *rgb, int w, int h, int max_edge,
                             int quality, int *ow, int *oh)
{
    float s = (float)max_edge / (float)(w > h ? w : h);
    int nw = w, nh = h;
    unsigned char *buf = (unsigned char *)rgb;
    if (s < 1.0f) {
        nw = (int)(w * s + 0.5f);
        nh = (int)(h * s + 0.5f);
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        buf = stbir_resize_uint8_linear(rgb, w, h, 0, NULL, nw, nh, 0, STBIR_RGB);
        if (!buf) return -1;
    }
    int ok = stbi_write_jpg(path, nw, nh, 3, buf, quality);
    if (buf != rgb) free(buf);
    if (ow) *ow = nw;
    if (oh) *oh = nh;
    return ok ? 0 : -1;
}

static int process_image(media_lib *m, media_item *it, const char *src, const char *dir)
{
    int w, h, n;
    unsigned char *rgb = stbi_load(src, &w, &h, &n, 3);
    if (!rgb) {
        snprintf(it->error, sizeof it->error, "not a supported image (%s)", stbi_failure_reason());
        return -1;
    }
    char path[700];
    snprintf(path, sizeof path, "%s/image.jpg", dir);
    int rc = write_jpeg_scaled(path, rgb, w, h, m->max_edge, 90, &it->width, &it->height);
    snprintf(path, sizeof path, "%s/thumb.jpg", dir);
    if (rc == 0) rc = write_jpeg_scaled(path, rgb, w, h, THUMB_EDGE, 80, NULL, NULL);
    stbi_image_free(rgb);
    if (rc) snprintf(it->error, sizeof it->error, "could not write the image");
    return rc;
}

static double probe_duration(media_lib *m, media_item *it, const char *src)
{
    char *argv[] = { "ffprobe", "-v", "error", "-show_entries", "format=duration",
                     "-of", "default=noprint_wrappers=1:nokey=1", (char *)src, NULL };
    char out[128];
    if (run_tool(m, argv, 0, it, out, sizeof out) != 0) return 0;
    return atof(out);
}

static int process_video(media_lib *m, media_item *it, const char *src, const char *dir)
{
    char dst[700], tmp[720], thumb[700];
    snprintf(dst, sizeof dst, "%s/video.mp4", dir);
    snprintf(tmp, sizeof tmp, "%s/video.tmp.mp4", dir);
    snprintf(thumb, sizeof thumb, "%s/thumb.jpg", dir);

    mp4_info info;
    int direct = mp4_probe(src, &info) == 0 && info.is_h264 &&
                 ((info.width <= 1920 && info.height <= 1080) || (info.width <= 1080 && info.height <= 1920)) &&
                 info.fps > 0 && info.fps <= 31.0;
    if (direct) {
        /* Already playable by the hardware decoder: keep it untouched. */
        if (rename(src, dst) != 0) {
            snprintf(it->error, sizeof it->error, "could not store the video");
            return -1;
        }
        it->width = info.width;
        it->height = info.height;
        it->duration = info.duration;
    } else {
        double dur = probe_duration(m, it, src);
        /* Hardware encoder first; software (libx264) if it refuses the file or is
         * missing. VIS_VIDEO_ENCODER overrides the first choice. */
        const char *env = getenv("VIS_VIDEO_ENCODER");
        const char *encoders[] = { env && *env ? env : VIDEO_ENCODER, "libx264" };
        int ok = 0;
        for (int e = 0; e < 2 && !ok; e++) {
            if (e == 1 && strcmp(encoders[0], encoders[1]) == 0) break;
            char *argv[] = {
                "ffmpeg", "-nostdin", "-y", "-i", (char *)src, "-an",
                "-vf", "scale='min(1920,iw)':'min(1080,ih)':force_original_aspect_ratio=decrease:force_divisible_by=2,fps=30,format=yuv420p",
                "-c:v", (char *)encoders[e], "-b:v", "8M",
                "-movflags", "+faststart", "-progress", "pipe:1", "-nostats", tmp, NULL,
            };
            ok = run_tool(m, argv, dur, it, NULL, 0) == 0;
            if (!ok) {
                unlink(tmp);
                fprintf(stderr, "media: %s: encoder %s failed%s\n", it->id, encoders[e], e == 0 ? ", trying libx264" : "");
                pthread_mutex_lock(&m->lock);
                int canceled = m->cancel_active;
                pthread_mutex_unlock(&m->lock);
                if (canceled) break;
            }
        }
        if (!ok) {
            snprintf(it->error, sizeof it->error, "conversion failed (unsupported or damaged video?)");
            return -1;
        }
        if (rename(tmp, dst) != 0) return -1;
        unlink(src);
        if (mp4_probe(dst, &info) == 0) {
            it->width = info.width;
            it->height = info.height;
            it->duration = info.duration;
        }
    }
    char ss[16];
    snprintf(ss, sizeof ss, "%.2f", it->duration > 2 ? 1.0 : 0.0);
    char *targv[] = { "ffmpeg", "-nostdin", "-y", "-ss", ss, "-i", dst, "-frames:v", "1",
                      "-vf", "scale=320:-2", thumb, NULL };
    run_tool(m, targv, 0, it, NULL, 0);   /* a missing thumbnail is not fatal */
    return 0;
}

static void *worker_main(void *arg)
{
    media_lib *m = arg;
    for (;;) {
        pthread_mutex_lock(&m->lock);
        while (!m->quit && m->qn == 0)
            pthread_cond_wait(&m->wake, &m->lock);
        if (m->quit) {
            pthread_mutex_unlock(&m->lock);
            break;
        }
        char id[MEDIA_ID_MAX];
        snprintf(id, sizeof id, "%s", m->queue[0]);
        memmove(m->queue, m->queue + 1, sizeof m->queue[0] * (size_t)--m->qn);
        media_item *live = find(m, id);
        media_item it;
        if (!live) {
            pthread_mutex_unlock(&m->lock);
            continue;
        }
        it = *live;
        snprintf(m->active, sizeof m->active, "%s", id);
        m->cancel_active = 0;
        pthread_mutex_unlock(&m->lock);

        char dir[600], src[700];
        item_dir(m, id, dir, sizeof dir);
        int rc = -1;
        it.error[0] = 0;
        if (find_src(m, id, src, sizeof src) == 0) {
            rc = it.kind == MK_VIDEO ? process_video(m, &it, src, dir) : process_image(m, &it, src, dir);
            if (rc == 0) unlink(src);
        } else {
            snprintf(it.error, sizeof it.error, "upload is missing");
        }

        pthread_mutex_lock(&m->lock);
        int canceled = m->cancel_active;
        m->active[0] = 0;
        live = find(m, id);
        if (canceled || !live) {
            pthread_mutex_unlock(&m->lock);
            remove_dir(dir);
            continue;
        }
        it.status = rc == 0 ? MS_READY : MS_FAILED;
        it.progress = rc == 0 ? 1.0f : 0.0f;
        *live = it;
        save_meta(m, &it);
        pthread_mutex_unlock(&m->lock);
        fprintf(stderr, "media: %s %s (%s)%s%s\n", id, rc == 0 ? "ready" : "failed", it.name,
                rc ? ": " : "", rc ? it.error : "");
    }
    return NULL;
}

/* ------------------------------------------------------------------ API -- */

static int mkdirs(const char *path)
{
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = 0;
            mkdir(tmp, 0755);
            *p = '/';
        }
    }
    return mkdir(tmp, 0755) == 0 || errno == EEXIST ? 0 : -1;
}

media_lib *media_open(const char *data_dir, int max_edge)
{
    media_lib *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    snprintf(m->dir, sizeof m->dir, "%s/media", data_dir);
    m->max_edge = max_edge;
    if (mkdirs(m->dir) != 0) {
        fprintf(stderr, "media: cannot create %s\n", m->dir);
        free(m);
        return NULL;
    }
    pthread_mutex_init(&m->lock, NULL);
    pthread_cond_init(&m->wake, NULL);

    DIR *d = opendir(m->dir);
    struct dirent *e;
    while (d && (e = readdir(d)) && m->n < MEDIA_MAX_ITEMS) {
        if (!media_id_valid(e->d_name)) continue;
        media_item it;
        char dir[600];
        item_dir(m, e->d_name, dir, sizeof dir);
        if (load_meta(m, e->d_name, &it) != 0) {
            remove_dir(dir);      /* an upload that never finished */
            continue;
        }
        if (it.status == MS_PROCESSING)
            snprintf(m->queue[m->qn++], MEDIA_ID_MAX, "%s", it.id);   /* resume after restart */
        m->items[m->n++] = it;
    }
    if (d) closedir(d);
    pthread_create(&m->worker, NULL, worker_main, m);
    if (m->qn) pthread_cond_signal(&m->wake);
    return m;
}

void media_close(media_lib *m)
{
    if (!m) return;
    pthread_mutex_lock(&m->lock);
    m->quit = 1;
    if (m->active_pid > 0) kill(m->active_pid, SIGTERM);
    pthread_cond_signal(&m->wake);
    pthread_mutex_unlock(&m->lock);
    pthread_join(m->worker, NULL);
    free(m);
}

int media_list(media_lib *m, media_item *out, int max)
{
    pthread_mutex_lock(&m->lock);
    int n = m->n < max ? m->n : max;
    memcpy(out, m->items, sizeof *out * (size_t)n);
    pthread_mutex_unlock(&m->lock);
    return n;
}

int media_get(media_lib *m, const char *id, media_item *out)
{
    pthread_mutex_lock(&m->lock);
    media_item *it = find(m, id);
    if (it) *out = *it;
    pthread_mutex_unlock(&m->lock);
    return it ? 0 : -1;
}

int media_file_path(media_lib *m, const char *id, char *out, size_t n)
{
    media_item it;
    if (!media_id_valid(id) || media_get(m, id, &it) != 0 || it.status != MS_READY) return -1;
    snprintf(out, n, "%s/%s/%s", m->dir, id, it.kind == MK_VIDEO ? "video.mp4" : "image.jpg");
    return 0;
}

int media_thumb_path(media_lib *m, const char *id, char *out, size_t n)
{
    media_item it;
    if (!media_id_valid(id) || media_get(m, id, &it) != 0 || it.status != MS_READY) return -1;
    snprintf(out, n, "%s/%s/thumb.jpg", m->dir, id);
    return access(out, R_OK) == 0 ? 0 : -1;
}

static void new_id(char out[MEDIA_ID_MAX])
{
    unsigned char r[4] = { 0 };
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        if (read(fd, r, sizeof r) != (ssize_t)sizeof r) { /* fall back to time only */ }
        close(fd);
    }
    snprintf(out, MEDIA_ID_MAX, "%08lx-%02x%02x%02x%02x", (unsigned long)time(NULL), r[0], r[1], r[2], r[3]);
}

int media_upload_begin(media_lib *m, const char *orig_name, long long size,
                       char id_out[MEDIA_ID_MAX], char *tmp_path, size_t n, const char **err)
{
    media_kind kind = media_kind_for_name(orig_name);
    if (!kind) {
        *err = "unsupported file type (images: jpg, png, gif, bmp; videos: mp4, mov, m4v, mkv, webm, avi)";
        return -1;
    }
    struct statvfs vfs;
    if (statvfs(m->dir, &vfs) == 0) {
        long long avail = (long long)vfs.f_bavail * (long long)vfs.f_frsize;
        long long need = (kind == MK_VIDEO ? size * 2 : size) + 200LL * 1024 * 1024;
        if (avail < need) {
            *err = "not enough free space on the SD card";
            return -1;
        }
    }
    char ext[8];
    lower_ext(orig_name, ext, sizeof ext);

    pthread_mutex_lock(&m->lock);
    if (m->n >= MEDIA_MAX_ITEMS) {
        pthread_mutex_unlock(&m->lock);
        *err = "the media library is full";
        return -1;
    }
    media_item *it = &m->items[m->n];
    memset(it, 0, sizeof *it);
    do new_id(it->id); while (find(m, it->id));
    /* display name: strip any path, keep printable ASCII */
    const char *base = strrchr(orig_name, '/');
    base = base ? base + 1 : orig_name;
    size_t j = 0;
    for (const char *p = base; *p && j < sizeof it->name - 1; p++)
        it->name[j++] = (*p >= 32 && *p < 127) ? *p : '_';
    it->kind = kind;
    it->status = MS_PROCESSING;
    it->bytes = size;
    snprintf(id_out, MEDIA_ID_MAX, "%s", it->id);
    char dir[600];
    item_dir(m, it->id, dir, sizeof dir);
    if (mkdir(dir, 0755) != 0) {
        pthread_mutex_unlock(&m->lock);
        *err = "could not create the media folder";
        return -1;
    }
    m->n++;
    pthread_mutex_unlock(&m->lock);
    snprintf(tmp_path, n, "%s/src.%s", dir, ext);
    return 0;
}

int media_upload_commit(media_lib *m, const char *id)
{
    pthread_mutex_lock(&m->lock);
    media_item *it = find(m, id);
    if (!it || m->qn >= MEDIA_MAX_ITEMS) {
        pthread_mutex_unlock(&m->lock);
        return -1;
    }
    save_meta(m, it);
    snprintf(m->queue[m->qn++], MEDIA_ID_MAX, "%s", id);
    pthread_cond_signal(&m->wake);
    pthread_mutex_unlock(&m->lock);
    return 0;
}

static void drop_item(media_lib *m, const char *id)
{
    for (int i = 0; i < m->n; i++) {
        if (strcmp(m->items[i].id, id) == 0) {
            m->items[i] = m->items[--m->n];
            break;
        }
    }
    for (int i = 0; i < m->qn; i++) {
        if (strcmp(m->queue[i], id) == 0) {
            memmove(m->queue + i, m->queue + i + 1, sizeof m->queue[0] * (size_t)(m->qn - i - 1));
            m->qn--;
            break;
        }
    }
}

void media_upload_abort(media_lib *m, const char *id)
{
    media_delete(m, id);
}

int media_delete(media_lib *m, const char *id)
{
    if (!media_id_valid(id)) return -1;
    char dir[600];
    item_dir(m, id, dir, sizeof dir);
    pthread_mutex_lock(&m->lock);
    if (!find(m, id)) {
        pthread_mutex_unlock(&m->lock);
        return -1;
    }
    drop_item(m, id);
    int active = strcmp(m->active, id) == 0;
    if (active) {
        /* The worker removes the folder when its job ends. */
        m->cancel_active = 1;
        if (m->active_pid > 0) kill(m->active_pid, SIGTERM);
    }
    pthread_mutex_unlock(&m->lock);
    if (!active) remove_dir(dir);
    return 0;
}
