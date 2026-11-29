/* Media library: upload → processing → ready → delete, for images and videos.
 * Video cases run only when ffmpeg is installed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "media/library.h"
#include "media/mp4probe.h"
#include "stb_image.h"
#include "stb_image_write.h"
#include "test.h"

static char root[] = "/tmp/vis-test-media-XXXXXX";

static int wait_done(media_lib *m, const char *id, media_item *out, int seconds)
{
    for (int i = 0; i < seconds * 20; i++) {
        if (media_get(m, id, out) != 0) return -1;
        if (out->status != MS_PROCESSING) return 0;
        struct timespec t = { 0, 50 * 1000 * 1000 };
        nanosleep(&t, NULL);
    }
    return -1;
}

static int copy_file(const char *from, const char *to)
{
    FILE *a = fopen(from, "rb"), *b = fopen(to, "wb");
    if (!a || !b) { if (a) fclose(a); if (b) fclose(b); return -1; }
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) fwrite(buf, 1, n, b);
    fclose(a);
    fclose(b);
    return 0;
}

static long long file_size(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 ? (long long)st.st_size : -1;
}

/* Upload `src` as `name`, wait for processing. Returns the final item. */
static int add(media_lib *m, const char *src, const char *name, media_item *out, char id[MEDIA_ID_MAX])
{
    char tmp[700];
    const char *err = NULL;
    if (media_upload_begin(m, name, file_size(src), id, tmp, sizeof tmp, &err) != 0) {
        fprintf(stderr, "  upload_begin: %s\n", err);
        return -1;
    }
    if (copy_file(src, tmp) != 0) return -1;
    media_upload_commit(m, id);
    return wait_done(m, id, out, 120);
}

static void test_kinds(void)
{
    CHECK(media_kind_for_name("a.JPG") == MK_IMAGE, "jpg");
    CHECK(media_kind_for_name("b.png") == MK_IMAGE, "png");
    CHECK(media_kind_for_name("c.MOV") == MK_VIDEO, "mov");
    CHECK(media_kind_for_name("d.exe") == 0, "exe rejected");
    CHECK(media_kind_for_name("noext") == 0, "no extension rejected");
    CHECK(media_id_valid("6740a1b2-0a1b2c3d"), "generated-style id valid");
    CHECK(!media_id_valid("../x") && !media_id_valid("A") && !media_id_valid(""), "unsafe ids rejected");
}

static void test_image(media_lib *m)
{
    /* 3000x1500 gradient PNG: should be scaled to a 1920 long edge. */
    int w = 3000, hgt = 1500;
    unsigned char *px = malloc((size_t)w * hgt * 3);
    for (int y = 0; y < hgt; y++)
        for (int x = 0; x < w; x++) {
            unsigned char *p = px + ((size_t)y * w + x) * 3;
            p[0] = (unsigned char)(x * 255 / w);
            p[1] = (unsigned char)(y * 255 / hgt);
            p[2] = 128;
        }
    char src[600];
    snprintf(src, sizeof src, "%s/in.png", root);
    stbi_write_png(src, w, hgt, 3, px, w * 3);
    free(px);

    media_item it;
    char id[MEDIA_ID_MAX];
    CHECK(add(m, src, "Our photo.png", &it, id) == 0, "image processed");
    CHECK(it.status == MS_READY, "image ready (%s)", it.error);
    CHECK(it.width == 1920 && it.height == 960, "scaled to 1920x960 (got %dx%d)", it.width, it.height);
    char path[700];
    CHECK(media_file_path(m, id, path, sizeof path) == 0, "file path");
    int iw, ih, n;
    CHECK(stbi_info(path, &iw, &ih, &n) && iw == 1920, "image.jpg readable, %d wide", iw);
    CHECK(media_thumb_path(m, id, path, sizeof path) == 0 && stbi_info(path, &iw, &ih, &n) && iw == 320,
          "thumbnail 320 wide");
    CHECK(strcmp(it.name, "Our photo.png") == 0, "display name kept");

    /* Survives a restart. */
    media_close(m);
    m = media_open(root, 1920);
    media_item again;
    CHECK(media_get(m, id, &again) == 0 && again.status == MS_READY, "persisted across reopen");

    CHECK(media_delete(m, id) == 0, "delete");
    CHECK(media_get(m, id, &again) != 0, "gone from list");
    char dir[700];
    snprintf(dir, sizeof dir, "%s/media/%s", root, id);
    CHECK(access(dir, F_OK) != 0, "folder removed");
    media_close(m);
}

static void test_bad_upload(media_lib *m)
{
    char src[600];
    snprintf(src, sizeof src, "%s/fake.jpg", root);
    FILE *f = fopen(src, "w");
    fputs("this is not a jpeg", f);
    fclose(f);
    media_item it;
    char id[MEDIA_ID_MAX];
    CHECK(add(m, src, "fake.jpg", &it, id) == 0, "processed");
    CHECK(it.status == MS_FAILED && it.error[0], "corrupt image fails with a message (%s)", it.error);
    media_delete(m, id);

    char tmp[700];
    const char *err = NULL;
    CHECK(media_upload_begin(m, "virus.exe", 10, id, tmp, sizeof tmp, &err) == -1 && err, "unsupported type refused");
}

static void test_video(media_lib *m)
{
    if (system("ffmpeg -version >/dev/null 2>&1") != 0) {
        fprintf(stderr, "  (ffmpeg not installed: skipping video cases)\n");
        return;
    }
    char direct[600], convert[600], cmd[1600];
    snprintf(direct, sizeof direct, "%s/ok.mp4", root);
    snprintf(convert, sizeof convert, "%s/big.mov", root);
#ifdef __APPLE__
    const char *enc = "h264_videotoolbox";
#else
    const char *enc = "libx264";
#endif
    /* Already suitable: 1280x720 30 fps H.264 MP4 -> kept as is. */
    snprintf(cmd, sizeof cmd, "ffmpeg -v error -y -f lavfi -i testsrc=size=1280x720:rate=30:duration=2 "
             "-c:v %s -pix_fmt yuv420p '%s'", enc, direct);
    CHECK(system(cmd) == 0, "made test mp4");
    /* Needs conversion: 60 fps MJPEG in a .mov. */
    snprintf(cmd, sizeof cmd, "ffmpeg -v error -y -f lavfi -i testsrc=size=640x360:rate=60:duration=2 "
             "-c:v mjpeg '%s'", convert);
    CHECK(system(cmd) == 0, "made test mov");

    media_item it;
    char id[MEDIA_ID_MAX], path[700];
    long long in_size = file_size(direct);
    CHECK(add(m, direct, "ok.mp4", &it, id) == 0 && it.status == MS_READY, "mp4 ready (%s)", it.error);
    CHECK(media_file_path(m, id, path, sizeof path) == 0 && file_size(path) == in_size, "suitable mp4 kept untouched");
    CHECK(it.width == 1280 && it.height == 720 && it.duration > 1.9, "probed %dx%d %.2fs", it.width, it.height, it.duration);
    CHECK(media_thumb_path(m, id, path, sizeof path) == 0, "video thumbnail");

    CHECK(add(m, convert, "big.mov", &it, id) == 0 && it.status == MS_READY, "mov converted (%s)", it.error);
    mp4_info info;
    CHECK(media_file_path(m, id, path, sizeof path) == 0 && mp4_probe(path, &info) == 0, "converted file is MP4");
    CHECK(info.is_h264 && info.fps <= 31, "converted to H.264 <=30 fps (%.1f fps)", info.fps);
}

int main(void)
{
    if (!mkdtemp(root)) return 1;
    RUN(test_kinds);
    media_lib *m = media_open(root, 1920);
    CHECK(m != NULL, "open library");
    fprintf(stderr, "test_bad_upload\n");
    test_bad_upload(m);
    fprintf(stderr, "test_image\n");
    test_image(m);     /* closes m */
    m = media_open(root, 1920);
    fprintf(stderr, "test_video\n");
    test_video(m);
    media_close(m);
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) fprintf(stderr, "could not clean %s\n", root);
    return TEST_SUMMARY();
}
