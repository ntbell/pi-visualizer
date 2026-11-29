/* vis — framed audio visualizer.
 *
 * Milestone 1: opens the display, starts audio capture and analysis, and draws
 * the test pattern. Modes, config and the dashboard arrive in later milestones. */
#include <getopt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>

#include "audio/analyzer.h"
#include "platform/platform.h"
#include "render/gl.h"
#include "render/palette.h"
#include "render/shader.h"
#include "render/testpattern.h"

static volatile sig_atomic_t g_quit;
static void on_signal(int sig) { (void)sig; g_quit = 1; }

static void usage(const char *argv0)
{
    fprintf(stderr,
        "usage: %s [options]\n"
        "  --size WxH        render size (default 1920x1080)\n"
        "  --file PATH       Mac only: play and analyze an audio file instead of the mic\n"
        "  --device NAME     Pi only: ALSA capture device\n"
        "  --palette NAME    Neon, Sunset, Ocean, Fire, Forest, Mono, Vaporwave, Ice\n"
        "  --bands N         number of frequency bands (default 64, max %d)\n"
        "  --mute            Mac only: analyze --file without playing it aloud\n"
        "  --stats           print FPS / frame time / CPU every 5 s\n"
        "  --screenshot PATH save a frame as PPM after --exit-after seconds, then quit\n"
        "  --exit-after S    quit after S seconds (default 3 with --screenshot)\n",
        argv0, VIS_MAX_BANDS);
}

/* Read back the current frame and write it as a binary PPM (bottom-up GL rows flipped). */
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

static double cpu_seconds(void)
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_utime.tv_sec + ru.ru_utime.tv_usec * 1e-6 +
           ru.ru_stime.tv_sec + ru.ru_stime.tv_usec * 1e-6;
}

int main(int argc, char **argv)
{
    plat_opts opts = { .width = 1920, .height = 1080, .refresh_hz = 60 };
    dsp_config dcfg = dsp_config_default();
    dcfg.sample_rate = VIS_SAMPLE_RATE;
    const char *palette_name = "Neon";
    const char *screenshot = NULL;
    double exit_after = 0;
    int stats = 0;

    static const struct option longopts[] = {
        { "size", required_argument, 0, 's' },
        { "file", required_argument, 0, 'f' },
        { "device", required_argument, 0, 'd' },
        { "palette", required_argument, 0, 'p' },
        { "bands", required_argument, 0, 'b' },
        { "stats", no_argument, 0, 'S' },
        { "mute", no_argument, 0, 'm' },
        { "screenshot", required_argument, 0, 'P' },
        { "exit-after", required_argument, 0, 'x' },
        { "help", no_argument, 0, 'h' },
        { 0, 0, 0, 0 },
    };
    for (int c; (c = getopt_long(argc, argv, "h", longopts, NULL)) != -1;) {
        switch (c) {
        case 's':
            if (sscanf(optarg, "%dx%d", &opts.width, &opts.height) != 2 || opts.width < 64 || opts.height < 64) {
                fprintf(stderr, "bad --size %s\n", optarg);
                return 2;
            }
            break;
        case 'f': opts.audio_file = optarg; break;
        case 'd': opts.audio_device = optarg; break;
        case 'p': palette_name = optarg; break;
        case 'b': dcfg.num_bands = atoi(optarg); break;
        case 'S': stats = 1; break;
        case 'm': opts.mute = 1; break;
        case 'P': screenshot = optarg; break;
        case 'x': exit_after = atof(optarg); break;
        default: usage(argv[0]); return c == 'h' ? 0 : 2;
        }
    }
    if (screenshot && exit_after <= 0)
        exit_after = 3.0;
    const palette *pal = palette_find(palette_name);
    if (!pal) {
        fprintf(stderr, "unknown palette %s\n", palette_name);
        return 2;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    plat_surface surf;
    if (plat_init(&opts, &surf) != 0)
        return 1;
    quad_init();

    testpattern tp;
    if (testpattern_init(&tp, pal) != 0) {
        plat_shutdown();
        return 1;
    }

    vis_ring ring;
    vis_analyzer an;
    if (ring_init(&ring, 1 << 16) != 0 || analyzer_start(&an, &ring, &dcfg) != 0) {
        fprintf(stderr, "audio analysis setup failed (check --bands)\n");
        plat_shutdown();
        return 1;
    }
    int audio_ok = plat_audio_start(&opts, &ring) == 0;
    if (!audio_ok)
        fprintf(stderr, "audio: no input; showing the test pattern without audio\n");

    audio_frame frame;
    memset(&frame, 0, sizeof frame);
    double t0 = plat_now(), stat_t = t0, stat_cpu = cpu_seconds(), draw_acc = 0;
    long frames = 0;

    while (!g_quit && plat_poll()) {
        double t = plat_now();
        analyzer_latest(&an, &frame);
        testpattern_draw(&tp, &frame, surf.fb_width, surf.fb_height, (float)(t - t0));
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

        if (stats && t - stat_t >= 5.0) {
            double cpu = cpu_seconds();
            fprintf(stderr, "stats: %.1f fps, %.2f ms draw (CPU side), %.1f%% CPU (of one core), %zu samples dropped\n",
                    frames / (t - stat_t), 1000.0 * draw_acc / frames,
                    100.0 * (cpu - stat_cpu) / (t - stat_t), atomic_load(&ring.dropped));
            stat_t = t;
            stat_cpu = cpu;
            frames = 0;
            draw_acc = 0;
        }
    }

    if (audio_ok)
        plat_audio_stop();
    analyzer_stop(&an);
    ring_free(&ring);
    testpattern_destroy(&tp);
    plat_shutdown();
    return 0;
}
