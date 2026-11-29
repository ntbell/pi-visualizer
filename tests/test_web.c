/* Dashboard server, headless: real HTTP requests (via curl) against the API
 * and the LAN-only protections. Needs curl; skips if it is missing. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "test.h"
#include "web/web.h"

#define PORT "18765"
#define BASE "http://127.0.0.1:" PORT
#define SELF "-H 'Origin: http://127.0.0.1:" PORT "'"

static char root[] = "/tmp/vis-test-web-XXXXXX";

/* Run curl, return the HTTP status; body (if wanted) into buf. */
static int http(const char *args, char *buf, size_t n)
{
    char cmd[2048];
    snprintf(cmd, sizeof cmd, "curl -s -m 10 -o %s/body -w '%%{http_code}' %s", root, args);
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    int code = 0;
    if (fscanf(p, "%d", &code) != 1) code = -1;
    pclose(p);
    if (buf && n) {
        char path[600];
        snprintf(path, sizeof path, "%s/body", root);
        FILE *f = fopen(path, "rb");
        size_t got = f ? fread(buf, 1, n - 1, f) : 0;
        if (f) fclose(f);
        buf[got] = 0;
    }
    return code;
}

int main(void)
{
    if (system("curl --version >/dev/null 2>&1") != 0) {
        fprintf(stderr, "curl not installed: skipping\n");
        return 0;
    }
    if (!mkdtemp(root)) return 1;
    char cfg_path[600];
    snprintf(cfg_path, sizeof cfg_path, "%s/config.json", root);
    config_store store;
    store_init(&store, cfg_path);
    media_lib *media = media_open(root, 1920);
    vis_status status;
    memset(&status, 0, sizeof status);
    pthread_mutex_init(&status.lock, NULL);
    status.started = (double)time(NULL);
    web_ctx ctx = { &store, media, NULL, &status, atoi(PORT), "test" };
    CHECK(web_start(&ctx) == 0, "server starts");

    char body[65536];
    fprintf(stderr, "requests\n");
    CHECK(http(BASE "/", body, sizeof body) == 200 && strstr(body, "<title>vis</title>"), "dashboard page");
    CHECK(http(BASE "/app.js", NULL, 0) == 200, "app.js");
    CHECK(http(BASE "/api/state", body, sizeof body) == 200 && strstr(body, "\"schema\""), "state");
    CHECK(http(BASE "/nope", NULL, 0) == 404, "unknown path 404");

    CHECK(http("-X PATCH -d '{\"mode\":\"radial\"}' " BASE "/api/config", NULL, 0) == 403, "PATCH without Origin blocked");
    CHECK(http("-X PATCH -H 'Origin: http://evil.com' -d '{\"mode\":\"radial\"}' " BASE "/api/config", NULL, 0) == 403,
          "cross-origin PATCH blocked");
    CHECK(http("-H 'Host: attacker.example' " BASE "/api/state", NULL, 0) == 403, "DNS-rebinding Host blocked");
    CHECK(http("-X PATCH " SELF " -d '{\"mode\":\"radial\"}' " BASE "/api/config", body, sizeof body) == 200 &&
          strstr(body, "\"mode\":\"radial\""), "same-origin PATCH applies");
    vis_config cfg;
    store_get(&store, &cfg, NULL);
    CHECK(cfg.mode == MODE_RADIAL, "store updated");
    CHECK(access(cfg_path, F_OK) == 0, "config saved to disk");
    CHECK(http("-X PATCH " SELF " -d '{\"display\":{\"rotation\":45}}' " BASE "/api/config", body, sizeof body) == 400 &&
          strstr(body, "rotation"), "invalid value rejected with a message");
    CHECK(http("-X PATCH " SELF " -d 'not json' " BASE "/api/config", NULL, 0) == 400, "bad JSON rejected");
    int tc = http("-X DELETE " SELF " '" BASE "/api/media/..%2f..%2fconfig.json'", NULL, 0);
    CHECK(tc == 400 || tc == 404, "traversal id rejected (%d)", tc);
    CHECK(access(cfg_path, F_OK) == 0, "config still there");
    CHECK(http("-H 'Connection: Upgrade' -H 'Upgrade: websocket' -H 'Sec-WebSocket-Version: 13' "
               "-H 'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==' -H 'Origin: http://evil.com' " BASE "/ws", NULL, 0) == 403,
          "cross-origin websocket blocked");

    char hdrs[600];
    snprintf(hdrs, sizeof hdrs, "-D %s/hdrs " BASE "/", root);
    http(hdrs, NULL, 0);
    char hpath[600], hbuf[4096] = "";
    snprintf(hpath, sizeof hpath, "%s/hdrs", root);
    FILE *hf = fopen(hpath, "r");
    if (hf) { size_t n = fread(hbuf, 1, sizeof hbuf - 1, hf); hbuf[n] = 0; fclose(hf); }
    CHECK(strstr(hbuf, "X-Frame-Options: DENY") && strstr(hbuf, "Content-Security-Policy"), "security headers");

    fprintf(stderr, "upload\n");
    char png[600], up[1200];
    snprintf(png, sizeof png, "%s/tiny.png", root);
    /* 1x1 PNG */
    static const unsigned char tiny[] = {
        0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0,0,0,0x0d,0x49,0x48,0x44,0x52,0,0,0,1,0,0,0,1,8,2,0,0,0,0x90,0x77,0x53,
        0xde,0,0,0,0x0c,0x49,0x44,0x41,0x54,0x08,0xd7,0x63,0xf8,0xcf,0xc0,0,0,3,1,1,0,0x18,0xdd,0x8d,0xb0,0,0,0,0,
        0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82 };
    FILE *f = fopen(png, "wb");
    fwrite(tiny, 1, sizeof tiny, f);
    fclose(f);
    snprintf(up, sizeof up, "-X PUT " SELF " --data-binary @%s '" BASE "/api/media?name=tiny.png'", png);
    CHECK(http(up, body, sizeof body) == 201 && strstr(body, "\"kind\":\"image\""), "upload accepted");
    snprintf(up, sizeof up, "-X PUT --data-binary @%s '" BASE "/api/media?name=tiny.png'", png);
    CHECK(http(up, NULL, 0) == 403, "upload without Origin blocked");
    snprintf(up, sizeof up, "-X PUT " SELF " --data-binary @%s '" BASE "/api/media?name=tiny.exe'", png);
    CHECK(http(up, NULL, 0) == 400, "unsupported type rejected");

    web_stop();
    media_close(media);
    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
    if (system(cmd) != 0) fprintf(stderr, "could not clean %s\n", root);
    return TEST_SUMMARY();
}
