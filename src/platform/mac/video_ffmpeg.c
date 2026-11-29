/* Mac dev video decoding: ffmpeg writes raw RGB frames to a pipe, a reader
 * thread keeps up to two decoded frames ready, and the render thread uploads
 * the frame due at the current playback time. Never built for the Pi. */
#include "media/video.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "media/mp4probe.h"

#define SLOTS 3

struct video {
    int w, h;
    double fps;
    pid_t pid;
    int fd;
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t cv;
    uint8_t *slot[SLOTS];
    int count, head;        /* ring of decoded frames */
    int quit, eof;
    GLuint tex;
    int have_tex;
    double clock;           /* playback seconds */
    long shown;             /* frame index currently in the texture */
};

static int read_full(int fd, uint8_t *buf, size_t n)
{
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, buf + got, n - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static void *reader(void *arg)
{
    video *v = arg;
    size_t fsize = (size_t)v->w * v->h * 3;
    uint8_t *tmp = malloc(fsize);
    while (tmp) {
        if (read_full(v->fd, tmp, fsize) != 0) break;
        pthread_mutex_lock(&v->lock);
        while (!v->quit && v->count == SLOTS)
            pthread_cond_wait(&v->cv, &v->lock);
        if (v->quit) {
            pthread_mutex_unlock(&v->lock);
            break;
        }
        int idx = (v->head + v->count) % SLOTS;
        uint8_t *swap = v->slot[idx];
        v->slot[idx] = tmp;
        tmp = swap;
        v->count++;
        pthread_mutex_unlock(&v->lock);
    }
    free(tmp);
    pthread_mutex_lock(&v->lock);
    v->eof = 1;
    pthread_mutex_unlock(&v->lock);
    return NULL;
}

video *video_open(const char *path)
{
    mp4_info info;
    if (mp4_probe(path, &info) != 0 || info.width <= 0 || info.height <= 0) {
        fprintf(stderr, "video: cannot read %s\n", path);
        return NULL;
    }
    video *v = calloc(1, sizeof *v);
    v->w = info.width;
    v->h = info.height;
    v->fps = info.fps > 1 ? info.fps : 30;
    v->shown = -1;
    for (int i = 0; i < SLOTS; i++)
        v->slot[i] = malloc((size_t)v->w * v->h * 3);

    int pfd[2];
    if (pipe(pfd) != 0) {
        free(v);
        return NULL;
    }
    v->pid = fork();
    if (v->pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        dup2(devnull, 0);
        dup2(pfd[1], 1);
        dup2(devnull, 2);
        close(pfd[0]);
        close(pfd[1]);
        execlp("ffmpeg", "ffmpeg", "-nostdin", "-stream_loop", "-1", "-i", path,
               "-an", "-f", "rawvideo", "-pix_fmt", "rgb24", "-", (char *)NULL);
        _exit(127);
    }
    close(pfd[1]);
    v->fd = pfd[0];
    pthread_mutex_init(&v->lock, NULL);
    pthread_cond_init(&v->cv, NULL);
    pthread_create(&v->thread, NULL, reader, v);

    glGenTextures(1, &v->tex);
    glBindTexture(GL_TEXTURE_2D, v->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, v->w, v->h, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL);
    fprintf(stderr, "video: %s %dx%d @ %.2f fps (ffmpeg, Mac dev)\n", path, v->w, v->h, v->fps);
    return v;
}

GLuint video_frame(video *v, float dt, float speed, int *w, int *h, int *external)
{
    v->clock += dt * speed;
    long due = (long)(v->clock * v->fps);
    uint8_t *frame = NULL;
    pthread_mutex_lock(&v->lock);
    /* Consume every frame that is due; upload only the newest. The upload
     * happens under the lock, so the reader can't recycle the buffer first. */
    while (v->count > 0 && v->shown < due) {
        frame = v->slot[v->head];
        v->head = (v->head + 1) % SLOTS;
        v->count--;
        v->shown++;
    }
    if (frame) {
        glBindTexture(GL_TEXTURE_2D, v->tex);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, v->w, v->h, GL_RGB, GL_UNSIGNED_BYTE, frame);
        v->have_tex = 1;
    }
    pthread_cond_signal(&v->cv);
    pthread_mutex_unlock(&v->lock);
    if (v->shown < due - 2 * v->fps)
        v->shown = due;    /* decoder can't keep up: stop accumulating debt */
    *w = v->w;
    *h = v->h;
    *external = 0;
    return v->have_tex ? v->tex : 0;
}

void video_close(video *v)
{
    if (!v) return;
    pthread_mutex_lock(&v->lock);
    v->quit = 1;
    pthread_cond_signal(&v->cv);
    pthread_mutex_unlock(&v->lock);
    kill(v->pid, SIGTERM);
    close(v->fd);
    pthread_join(v->thread, NULL);
    waitpid(v->pid, NULL, 0);
    for (int i = 0; i < SLOTS; i++) free(v->slot[i]);
    glDeleteTextures(1, &v->tex);
    free(v);
}
