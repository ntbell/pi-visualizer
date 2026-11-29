/* vis — framed audio visualizer.
 *
 * Threads: render (this one), audio capture (platform), analysis, media
 * processing, image loading, and the dashboard's web server (low priority). */
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>

#include "app/status.h"
#include "audio/analyzer.h"
#include "cJSON.h"
#include "config/config.h"
#include "media/library.h"
#include "platform/platform.h"
#include "render/gl.h"
#include "render/renderer.h"
#include "web/web.h"

#ifdef __APPLE__
#define DEFAULT_DATA "./data"
#define DEFAULT_PORT 8080
#define PLATFORM_NAME "mac"
#else
#define DEFAULT_DATA "/var/lib/vis"
#define DEFAULT_PORT 80
#define PLATFORM_NAME "pi"
#endif

static volatile sig_atomic_t g_quit;
static void on_signal(int sig) { (void)sig; g_quit = 1; }

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s [options]\n"
        "  --data DIR        settings and media folder (default " DEFAULT_DATA ")\n"
        "  --port N          dashboard port (default %d; 0 disables the dashboard)\n"
        "  --set JSON        apply settings for this run only, e.g. '{\"mode\":\"tunnel\"}'\n"
        "  --file PATH       Mac only: play and analyze an audio file instead of the mic\n"
        "  --mute            Mac only: analyze --file without playing it aloud\n"
        "  --stats           print FPS / frame time / CPU every 5 s\n"
        "  --screenshot PATH save a frame as PPM after --exit-after seconds, then quit\n"
        "  --exit-after S    quit after S seconds (default 3 with --screenshot)\n",
        argv0, DEFAULT_PORT);
}

static double cpu_seconds(void)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 +
           ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
}

static float read_temp(void)
{
    FILE *f = fopen("/sys/class/thermal/thermal_zone0/temp", "r");
    if (!f) return -1;
    long milli = 0;
    int ok = fscanf(f, "%ld", &milli) == 1;
    fclose(f);
    return ok ? milli / 1000.0f : -1;
}

static int save_ppm(const char *path, int w, int h)
{
    unsigned char *px = malloc((size_t)w * h * 4);
    if (!px) return -1;
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, px);
    FILE *fp = fopen(path, "wb");
    if (!fp) { free(px); return -1; }
    fprintf(fp, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--)
        for (int x = 0; x < w; x++)
            fwrite(px + ((size_t)y * w + x) * 4, 1, 3, fp);
    fclose(fp);
    free(px);
    return 0;
}

static int audio_changed(const vis_config *a, const vis_config *b)
{
    return memcmp(&a->audio, &b->audio, sizeof a->audio) != 0;
}

int main(int argc, char **argv)
{
    const char *data_dir = DEFAULT_DATA, *set_json = NULL, *screenshot = NULL;
    int port = DEFAULT_PORT, stats = 0;
    double exit_after = 0;
    plat_opts opts = { 0 };

    static const struct option longopts[] = {
        { "data", required_argument, 0, 'D' },
        { "port", required_argument, 0, 'p' },
        { "set", required_argument, 0, 's' },
        { "file", required_argument, 0, 'f' },
        { "mute", no_argument, 0, 'm' },
        { "stats", no_argument, 0, 'S' },
        { "screenshot", required_argument, 0, 'P' },
        { "exit-after", required_argument, 0, 'x' },
        { "help", no_argument, 0, 'h' },
        { 0, 0, 0, 0 },
    };
    for (int c; (c = getopt_long(argc, argv, "h", longopts, NULL)) != -1;) {
        switch (c) {
        case 'D': data_dir = optarg; break;
        case 'p': port = atoi(optarg); break;
        case 's': set_json = optarg; break;
        case 'f': opts.audio_file = optarg; break;
        case 'm': opts.mute = 1; break;
        case 'S': stats = 1; break;
        case 'P': screenshot = optarg; break;
        case 'x': exit_after = atof(optarg); break;
        default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    if (screenshot && exit_after <= 0)
        exit_after = 3.0;

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    mkdir(data_dir, 0755);

    /* Settings. */
    char cfg_path[600];
    snprintf(cfg_path, sizeof cfg_path, "%s/config.json", data_dir);
    config_store store;
    store_init(&store, cfg_path);
    if (set_json) {
        cJSON *j = cJSON_Parse(set_json);
        const char *err = NULL;
        if (!j || config_apply_json(&store.cfg, j, &err) != 0) {
            fprintf(stderr, "--set: %s\n", j ? err : "invalid JSON");
            cJSON_Delete(j);
            return 2;
        }
        cJSON_Delete(j);
    }
    vis_config cfg;
    uint64_t cfg_version;
    store_get(&store, &cfg, &cfg_version);

    /* Display. */
    opts.width = cfg.display.width;
    opts.height = cfg.display.height;
    opts.refresh_hz = cfg.display.refresh_hz;
    opts.connector = cfg.display.connector;
    opts.audio_device = cfg.audio.device;
    opts.audio_channel = cfg.audio.channel;
    plat_surface surf;
    if (plat_init(&opts, &surf) != 0)
        return 1;
    plat_set_frame_interval(cfg.display.fps == 30 ? 2 : 1);

    int max_edge = cfg.display.width > cfg.display.height ? cfg.display.width : cfg.display.height;
    media_lib *media = media_open(data_dir, max_edge);
    if (!media)
        fprintf(stderr, "media: library unavailable; media modes will be empty\n");

    renderer *rend = renderer_create(media);
    if (!rend) {
        plat_shutdown();
        return 1;
    }

    /* Audio. */
    vis_ring ring;
    vis_analyzer an;
    dsp_config dcfg = config_dsp(&cfg, VIS_SAMPLE_RATE);
    if (ring_init(&ring, 1 << 16) != 0 || analyzer_start(&an, &ring, &dcfg) != 0) {
        fprintf(stderr, "audio analysis setup failed\n");
        plat_shutdown();
        return 1;
    }
    int audio_ok = plat_audio_start(&opts, &ring) == 0;
    if (!audio_ok)
        fprintf(stderr, "audio: no input; visuals will rest until the mic works\n");

    /* Dashboard. */
    vis_status status;
    memset(&status, 0, sizeof status);
    pthread_mutex_init(&status.lock, NULL);
    status.started = (double)time(NULL);
    status.audio_ok = audio_ok;
    status.temp_c = -1;
    web_ctx web = { &store, media, &an, &status, port, PLATFORM_NAME };
    int web_ok = port > 0 && web_start(&web) == 0;

    audio_frame frame;
    memset(&frame, 0, sizeof frame);
    double t0 = plat_now(), stat_t = t0, stat_cpu = cpu_seconds(), draw_acc = 0;
    long frames = 0;

    while (!g_quit && plat_poll()) {
        if (store_version(&store) != cfg_version) {
            vis_config next;
            store_get(&store, &next, &cfg_version);
            if (audio_changed(&cfg, &next)) {
                dsp_config d = config_dsp(&next, VIS_SAMPLE_RATE);
                analyzer_reconfigure(&an, &d);
            }
            if (next.display.fps != cfg.display.fps)
                plat_set_frame_interval(next.display.fps == 30 ? 2 : 1);
            cfg = next;
        }

        double t = plat_now();
        analyzer_latest(&an, &frame);
        renderer_frame(rend, &cfg, &frame, surf.fb_width, surf.fb_height, t);
        draw_acc += plat_now() - t;

        if (exit_after > 0 && t - t0 >= exit_after) {
            if (screenshot) {
                if (save_ppm(screenshot, surf.fb_width, surf.fb_height) == 0)
                    fprintf(stderr, "screenshot: %s (%dx%d)\n", screenshot, surf.fb_width, surf.fb_height);
                else
                    fprintf(stderr, "screenshot: cannot write %s\n", screenshot);
            }
            break;
        }
        plat_present(&surf);
        frames++;

        if (t - stat_t >= 2.0) {
            double cpu = cpu_seconds();
            float fps = (float)(frames / (t - stat_t));
            float cpu_pct = (float)(100.0 * (cpu - stat_cpu) / (t - stat_t));
            float ms = (float)(1000.0 * draw_acc / (frames ? frames : 1));
            pthread_mutex_lock(&status.lock);
            status.fps = fps;
            status.cpu = cpu_pct;
            status.frame_ms = ms;
            status.temp_c = read_temp();
            status.dropped = (long)atomic_load(&ring.dropped);
            status.fb_w = surf.fb_width;
            status.fb_h = surf.fb_height;
            pthread_mutex_unlock(&status.lock);
            if (stats)
                fprintf(stderr, "stats: %s %.1f fps, %.2f ms CPU per frame, %.1f%% CPU (of one core)\n",
                        MODES[cfg.mode].id, fps, ms, cpu_pct);
            stat_t = t;
            stat_cpu = cpu;
            frames = 0;
            draw_acc = 0;
        }
    }

    if (web_ok)
        web_stop();
    if (audio_ok)
        plat_audio_stop();
    analyzer_stop(&an);
    ring_free(&ring);
    renderer_destroy(rend);
    media_close(media);
    plat_shutdown();
    return 0;
}
