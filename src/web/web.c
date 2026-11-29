#include "web/web.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include "cJSON.h"
#include "civetweb.h"
#include "web/access.h"
#include "webassets.h"   /* generated: embedded dashboard files */

#define MAX_BODY     (256 * 1024)
#define MAX_UPLOAD   (2LL * 1024 * 1024 * 1024)
#define MAX_WS       8

static struct mg_context *g_ctx;
static web_ctx *W;
static char g_hostname[64] = "vis";

static pthread_mutex_t ws_lock = PTHREAD_MUTEX_INITIALIZER;
static struct mg_connection *ws_conns[MAX_WS];
static int ws_n;
static pthread_t ws_thread;
static volatile int ws_run;

static const char *SECURITY_HEADERS =
    "Cache-Control: no-store\r\n"
    "X-Content-Type-Options: nosniff\r\n"
    "X-Frame-Options: DENY\r\n"
    "Referrer-Policy: no-referrer\r\n"
    "Content-Security-Policy: default-src 'self'; img-src 'self' data: blob:; "
    "connect-src 'self' ws: wss:; style-src 'self' 'unsafe-inline'; frame-ancestors 'none'\r\n";

/* ---------------------------------------------------------------- helpers -- */

static int send_body(struct mg_connection *c, int code, const char *type, const void *body, size_t len)
{
    mg_printf(c, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n%s\r\n",
              code, mg_get_response_code_text(c, code), type, len, SECURITY_HEADERS);
    if (len) mg_write(c, body, len);
    return code;
}

static int send_json(struct mg_connection *c, int code, cJSON *j)
{
    char *s = cJSON_PrintUnformatted(j);
    cJSON_Delete(j);
    int rc = send_body(c, code, "application/json", s ? s : "{}", s ? strlen(s) : 2);
    free(s);
    return rc;
}

static int send_error(struct mg_connection *c, int code, const char *msg)
{
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "error", msg);
    return send_json(c, code, j);
}

static cJSON *item_json(const media_item *it)
{
    static const char *status[] = { "ready", "processing", "failed" };
    cJSON *j = cJSON_CreateObject();
    cJSON_AddStringToObject(j, "id", it->id);
    cJSON_AddStringToObject(j, "name", it->name);
    cJSON_AddStringToObject(j, "kind", it->kind == MK_VIDEO ? "video" : "image");
    cJSON_AddStringToObject(j, "status", status[it->status]);
    cJSON_AddNumberToObject(j, "progress", it->progress);
    cJSON_AddNumberToObject(j, "width", it->width);
    cJSON_AddNumberToObject(j, "height", it->height);
    cJSON_AddNumberToObject(j, "duration", it->duration);
    cJSON_AddNumberToObject(j, "bytes", (double)it->bytes);
    cJSON_AddStringToObject(j, "error", it->error);
    return j;
}

static cJSON *media_json(void)
{
    static media_item items[MEDIA_MAX_ITEMS];   /* only touched under the list lock below */
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    cJSON *arr = cJSON_CreateArray();
    if (!W->media) return arr;
    pthread_mutex_lock(&lock);
    int n = media_list(W->media, items, MEDIA_MAX_ITEMS);
    for (int i = 0; i < n; i++)
        cJSON_AddItemToArray(arr, item_json(&items[i]));
    pthread_mutex_unlock(&lock);
    return arr;
}

static cJSON *status_json(void)
{
    vis_status *s = W->status;
    cJSON *j = cJSON_CreateObject();
    pthread_mutex_lock(&s->lock);
    cJSON_AddNumberToObject(j, "fps", s->fps);
    cJSON_AddNumberToObject(j, "cpu", s->cpu);
    cJSON_AddNumberToObject(j, "frame_ms", s->frame_ms);
    cJSON_AddNumberToObject(j, "temp_c", s->temp_c);
    cJSON_AddNumberToObject(j, "uptime_s", difftime(time(NULL), (time_t)s->started));
    cJSON_AddBoolToObject(j, "audio_ok", s->audio_ok);
    cJSON_AddNumberToObject(j, "dropped", (double)s->dropped);
    cJSON_AddNumberToObject(j, "width", s->fb_w);
    cJSON_AddNumberToObject(j, "height", s->fb_h);
    pthread_mutex_unlock(&s->lock);
    cJSON_AddStringToObject(j, "platform", W->platform);
    cJSON_AddStringToObject(j, "hostname", g_hostname);
    return j;
}

static cJSON *schema_json(void)
{
    static const char *types[] = { "float", "int", "bool", "enum" };
    static const char *media[] = { "none", "video", "image", "slideshow" };
    cJSON *j = cJSON_CreateObject();
    cJSON *modes = cJSON_AddArrayToObject(j, "modes");
    for (int m = 0; m < MODE_COUNT; m++) {
        cJSON *mo = cJSON_CreateObject();
        cJSON_AddStringToObject(mo, "id", MODES[m].id);
        cJSON_AddStringToObject(mo, "name", MODES[m].name);
        cJSON_AddStringToObject(mo, "desc", MODES[m].desc);
        cJSON_AddStringToObject(mo, "media", media[MODES[m].media]);
        cJSON_AddBoolToObject(mo, "effects", MODES[m].effects);
        cJSON *ps = cJSON_AddArrayToObject(mo, "params");
        for (int p = 0; p < MODES[m].nparams; p++) {
            const param_def *pd = &MODES[m].params[p];
            cJSON *po = cJSON_CreateObject();
            cJSON_AddStringToObject(po, "key", pd->key);
            cJSON_AddStringToObject(po, "label", pd->label);
            cJSON_AddStringToObject(po, "type", types[pd->type]);
            cJSON_AddNumberToObject(po, "min", pd->min);
            cJSON_AddNumberToObject(po, "max", pd->max);
            cJSON_AddNumberToObject(po, "step", pd->step);
            if (pd->options) {
                cJSON *opts = cJSON_AddArrayToObject(po, "options");
                for (int o = 0; pd->options[o]; o++)
                    cJSON_AddItemToArray(opts, cJSON_CreateString(pd->options[o]));
            }
            cJSON_AddItemToArray(ps, po);
        }
        cJSON_AddItemToArray(modes, mo);
    }
    cJSON *fx = cJSON_AddArrayToObject(j, "effects");
    for (int f = 0; f < FX_COUNT; f++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "id", EFFECTS[f].id);
        cJSON_AddStringToObject(e, "name", EFFECTS[f].name);
        cJSON_AddStringToObject(e, "desc", EFFECTS[f].desc);
        cJSON_AddBoolToObject(e, "distorts", EFFECTS[f].distorts);
        cJSON_AddItemToArray(fx, e);
    }
    cJSON *pre = cJSON_AddArrayToObject(j, "presets");
    for (int i = 0; i < PRESET_COUNT; i++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "id", PRESETS[i].id);
        cJSON_AddStringToObject(e, "name", PRESETS[i].name);
        cJSON_AddStringToObject(e, "desc", PRESETS[i].desc);
        cJSON_AddItemToObject(e, "patch", cJSON_Parse(PRESETS[i].patch));
        cJSON_AddItemToArray(pre, e);
    }
    cJSON *dr = cJSON_AddArrayToObject(j, "drivers");
    for (int d = 0; d < DRV_COUNT; d++) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "id", DRIVER_IDS[d]);
        cJSON_AddStringToObject(e, "name", DRIVER_NAMES[d]);
        cJSON_AddItemToArray(dr, e);
    }
    cJSON *pals = cJSON_AddArrayToObject(j, "palettes");
    for (int i = 0; i < palette_builtin_count(); i++) {
        const palette *p = palette_builtin(i);
        cJSON *po = cJSON_CreateObject();
        cJSON_AddStringToObject(po, "name", p->name);
        cJSON *stops = cJSON_AddArrayToObject(po, "stops");
        for (int s = 0; s < p->count; s++) {
            char hex[8];
            snprintf(hex, sizeof hex, "#%06x", p->stops[s]);
            cJSON_AddItemToArray(stops, cJSON_CreateString(hex));
        }
        cJSON_AddItemToArray(pals, po);
    }
    return j;
}

static char *read_body(struct mg_connection *c, size_t *len_out)
{
    const struct mg_request_info *ri = mg_get_request_info(c);
    if (ri->content_length < 0 || ri->content_length > MAX_BODY) return NULL;
    size_t len = (size_t)ri->content_length;
    char *buf = malloc(len + 1);
    if (!buf) return NULL;
    size_t got = 0;
    while (got < len) {
        int r = mg_read(c, buf + got, len - got);
        if (r <= 0) break;
        got += (size_t)r;
    }
    if (got != len) {
        free(buf);
        return NULL;
    }
    buf[len] = 0;
    if (len_out) *len_out = len;
    return buf;
}

/* --------------------------------------------------------------- handlers -- */

static int h_state(struct mg_connection *c)
{
    vis_config cfg;
    store_get(W->store, &cfg, NULL);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddItemToObject(j, "config", config_to_json(&cfg));
    cJSON_AddItemToObject(j, "schema", schema_json());
    cJSON_AddItemToObject(j, "media", media_json());
    cJSON_AddItemToObject(j, "status", status_json());
    return send_json(c, 200, j);
}

static int h_patch_config(struct mg_connection *c)
{
    char *body = read_body(c, NULL);
    if (!body) return send_error(c, 400, "body missing or too large");
    cJSON *patch = cJSON_Parse(body);
    free(body);
    if (!patch) return send_error(c, 400, "invalid JSON");
    const char *err = NULL;
    int rc = store_patch(W->store, patch, &err);
    cJSON_Delete(patch);
    if (rc) return send_error(c, 400, err);
    vis_config cfg;
    store_get(W->store, &cfg, NULL);
    return send_json(c, 200, config_to_json(&cfg));
}

static int h_upload(struct mg_connection *c)
{
    const struct mg_request_info *ri = mg_get_request_info(c);
    char name[256] = "";
    if (!ri->query_string ||
        mg_get_var(ri->query_string, strlen(ri->query_string), "name", name, sizeof name) <= 0)
        return send_error(c, 400, "missing ?name=");
    if (ri->content_length <= 0) return send_error(c, 411, "Content-Length required");
    if (ri->content_length > MAX_UPLOAD) return send_error(c, 413, "file too large (2 GB max)");

    char id[MEDIA_ID_MAX], path[700];
    const char *err = NULL;
    if (media_upload_begin(W->media, name, ri->content_length, id, path, sizeof path, &err))
        return send_error(c, 400, err);

    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    long long left = ri->content_length;
    int ok = fd >= 0;
    char buf[64 * 1024];
    while (ok && left > 0) {
        int r = mg_read(c, buf, left < (long long)sizeof buf ? (size_t)left : sizeof buf);
        if (r <= 0) { ok = 0; break; }
        ssize_t w = write(fd, buf, (size_t)r);
        if (w != r) ok = 0;
        left -= r;
    }
    if (fd >= 0 && close(fd) != 0) ok = 0;
    if (!ok) {
        media_upload_abort(W->media, id);
        return send_error(c, 500, "upload interrupted or disk full");
    }
    media_upload_commit(W->media, id);
    media_item it;
    if (media_get(W->media, id, &it) != 0) return send_error(c, 500, "upload vanished");
    return send_json(c, 201, item_json(&it));
}

static void unref_media(vis_config *cfg, void *arg)
{
    const char *id = arg;
    if (strcmp(cfg->media.video, id) == 0) cfg->media.video[0] = 0;
    if (strcmp(cfg->media.image, id) == 0) cfg->media.image[0] = 0;
    int n = 0;
    for (int i = 0; i < cfg->media.nslideshow; i++)
        if (strcmp(cfg->media.slideshow[i], id) != 0)
            memmove(cfg->media.slideshow[n++], cfg->media.slideshow[i], MEDIA_ID_MAX);
    cfg->media.nslideshow = n;
}

static int h_delete(struct mg_connection *c, const char *id)
{
    if (!media_id_valid(id)) return send_error(c, 400, "invalid id");
    if (media_delete(W->media, id) != 0) return send_error(c, 404, "no such media");
    char copy[MEDIA_ID_MAX];
    snprintf(copy, sizeof copy, "%s", id);
    store_edit(W->store, unref_media, copy);
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "ok", 1);
    return send_json(c, 200, j);
}

static int h_thumb(struct mg_connection *c, const char *id)
{
    char path[700];
    if (!media_id_valid(id) || media_thumb_path(W->media, id, path, sizeof path) != 0)
        return send_error(c, 404, "no thumbnail");
    FILE *f = fopen(path, "rb");
    if (!f) return send_error(c, 404, "no thumbnail");
    static const size_t MAX = 512 * 1024;
    char *buf = malloc(MAX);
    size_t n = buf ? fread(buf, 1, MAX, f) : 0;
    fclose(f);
    int rc = send_body(c, 200, "image/jpeg", buf, n);
    free(buf);
    return rc;
}

static int on_request(struct mg_connection *c, void *cb)
{
    (void)cb;
    const struct mg_request_info *ri = mg_get_request_info(c);
    const char *m = ri->request_method, *u = ri->local_uri;
    int get = strcmp(m, "GET") == 0 || strcmp(m, "HEAD") == 0;

    if (get && (strcmp(u, "/") == 0 || strcmp(u, "/index.html") == 0))
        return send_body(c, 200, "text/html; charset=utf-8", web_index_html, strlen(web_index_html));
    if (get && strcmp(u, "/app.js") == 0)
        return send_body(c, 200, "text/javascript; charset=utf-8", web_app_js, strlen(web_app_js));
    if (get && strcmp(u, "/app.css") == 0)
        return send_body(c, 200, "text/css; charset=utf-8", web_app_css, strlen(web_app_css));
    if (get && strcmp(u, "/favicon.svg") == 0)
        return send_body(c, 200, "image/svg+xml", web_favicon_svg, strlen(web_favicon_svg));

    if (get && strcmp(u, "/api/state") == 0) return h_state(c);
    if (get && strcmp(u, "/api/status") == 0) return send_json(c, 200, status_json());
    if (get && strcmp(u, "/api/media") == 0) return send_json(c, 200, media_json());
    if (strcmp(m, "PATCH") == 0 && strcmp(u, "/api/config") == 0) return h_patch_config(c);
    if (strcmp(m, "PUT") == 0 && strcmp(u, "/api/media") == 0) {
        if (!W->media) return send_error(c, 503, "media library unavailable");
        return h_upload(c);
    }
    if (strncmp(u, "/api/media/", 11) == 0 && W->media) {
        char id[MEDIA_ID_MAX + 8];
        snprintf(id, sizeof id, "%s", u + 11);
        char *slash = strchr(id, '/');
        if (slash && get && strcmp(slash, "/thumb") == 0) {
            *slash = 0;
            return h_thumb(c, id);
        }
        if (!slash && strcmp(m, "DELETE") == 0) return h_delete(c, id);
    }
    return send_error(c, 404, "not found");
}

/* Every request: LAN source, our own Host, same-origin for anything that changes state. */
static int on_begin_request(struct mg_connection *c)
{
    const struct mg_request_info *ri = mg_get_request_info(c);
    if (!access_addr_local(ri->remote_addr)) {
        send_error(c, 403, "this dashboard is only available on the local network");
        return 403;
    }
    const char *host = mg_get_header(c, "Host");
    if (!access_host_ok(host, g_hostname)) {
        send_error(c, 403, "unexpected Host header");
        return 403;
    }
    const char *upgrade = mg_get_header(c, "Upgrade");
    int changes = strcmp(ri->request_method, "GET") != 0 && strcmp(ri->request_method, "HEAD") != 0;
    if (changes || (upgrade && strcasecmp(upgrade, "websocket") == 0)) {
        if (!access_origin_ok(mg_get_header(c, "Origin"), host)) {
            send_error(c, 403, "cross-origin request blocked");
            return 403;
        }
    }
    return 0;
}

static void *on_init_thread(const struct mg_context *ctx, int type)
{
    (void)ctx; (void)type;
#ifdef __linux__
    /* Keep the dashboard from ever competing with rendering. */
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);
#endif
    return NULL;
}

static int on_log(const struct mg_connection *c, const char *msg)
{
    (void)c;
    fprintf(stderr, "web: %s\n", msg);
    return 1;
}

/* ------------------------------------------------------------- websocket -- */

static int ws_connect(const struct mg_connection *c, void *cb)
{
    (void)c; (void)cb;
    pthread_mutex_lock(&ws_lock);
    int full = ws_n >= MAX_WS;
    pthread_mutex_unlock(&ws_lock);
    return full;    /* non-zero rejects */
}

static void ws_ready(struct mg_connection *c, void *cb)
{
    (void)cb;
    pthread_mutex_lock(&ws_lock);
    if (ws_n < MAX_WS) ws_conns[ws_n++] = c;
    pthread_mutex_unlock(&ws_lock);
}

static int ws_data(struct mg_connection *c, int op, char *data, size_t len, void *cb)
{
    (void)c; (void)op; (void)data; (void)len; (void)cb;
    return 1;   /* keep open; the client never needs to send anything */
}

static void ws_close(const struct mg_connection *c, void *cb)
{
    (void)cb;
    pthread_mutex_lock(&ws_lock);
    for (int i = 0; i < ws_n; i++)
        if (ws_conns[i] == c) {
            ws_conns[i] = ws_conns[--ws_n];
            break;
        }
    pthread_mutex_unlock(&ws_lock);
}

static void *ws_broadcast(void *arg)
{
    (void)arg;
    audio_frame f;
    unsigned char msg[VIS_MAX_BANDS + 16];
    struct timespec nap = { 0, 66 * 1000 * 1000 };
    while (ws_run) {
        nanosleep(&nap, NULL);
        pthread_mutex_lock(&ws_lock);
        int n = ws_n;
        pthread_mutex_unlock(&ws_lock);
        if (n == 0 || !W->analyzer) continue;

        analyzer_latest(W->analyzer, &f);
        int nb = f.num_bands;
        size_t len = 0;
        msg[len++] = (unsigned char)nb;
        for (int i = 0; i < nb; i++) msg[len++] = (unsigned char)(f.bands[i] * 255.0f);
        for (int g = 0; g < 3; g++) msg[len++] = (unsigned char)(f.group[g] * 255.0f);
        for (int g = 0; g < 3; g++) msg[len++] = (unsigned char)(f.pulse[g] * 255.0f);
        msg[len++] = (unsigned char)(f.level * 255.0f);
        msg[len++] = (unsigned char)(f.centroid * 255.0f);
        msg[len++] = (unsigned char)(f.silent ? 1 : 0);
        float db = f.rms_db < -100 ? -100 : f.rms_db > 0 ? 0 : f.rms_db;   /* dBFS, sent as level + 100 */
        msg[len++] = (unsigned char)(db + 100.0f + 0.5f);

        /* Holding ws_lock keeps a closing connection from being freed mid-write. */
        pthread_mutex_lock(&ws_lock);
        for (int i = 0; i < ws_n; i++)
            mg_websocket_write(ws_conns[i], MG_WEBSOCKET_OPCODE_BINARY, (const char *)msg, len);
        pthread_mutex_unlock(&ws_lock);
    }
    return NULL;
}

/* ------------------------------------------------------------- lifecycle -- */

int web_start(web_ctx *ctx)
{
    W = ctx;
    if (gethostname(g_hostname, sizeof g_hostname) == 0) {
        char *dot = strchr(g_hostname, '.');
        if (dot) *dot = 0;
    }
    mg_init_library(MG_FEATURES_WEBSOCKET);
    char port[16];
    /* IPv4 only: nothing listens on (possibly global) IPv6 addresses. */
    snprintf(port, sizeof port, "%d", ctx->port);
    const char *options[] = {
        "listening_ports", port,
        "num_threads", "4",
        "request_timeout_ms", "60000",
        "enable_keep_alive", "yes",
        "websocket_timeout_ms", "3600000",
        NULL,
    };
    struct mg_callbacks cb;
    memset(&cb, 0, sizeof cb);
    cb.begin_request = on_begin_request;
    cb.init_thread = on_init_thread;
    cb.log_message = on_log;
    g_ctx = mg_start(&cb, NULL, options);
    if (!g_ctx) {
        fprintf(stderr, "web: cannot listen on port %d\n", ctx->port);
        return -1;
    }
    mg_set_request_handler(g_ctx, "/", on_request, NULL);
    mg_set_websocket_handler(g_ctx, "/ws", ws_connect, ws_ready, ws_data, ws_close, NULL);
    ws_run = 1;
    pthread_create(&ws_thread, NULL, ws_broadcast, NULL);
    fprintf(stderr, "web: dashboard on http://%s.local%s%s (port %d)\n", g_hostname,
            ctx->port == 80 ? "" : ":", ctx->port == 80 ? "" : port, ctx->port);
    return 0;
}

void web_stop(void)
{
    if (!g_ctx) return;
    ws_run = 0;
    pthread_join(ws_thread, NULL);
    mg_stop(g_ctx);
    g_ctx = NULL;
    mg_exit_library();
}
