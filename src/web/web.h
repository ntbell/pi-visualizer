/* Dashboard: embedded CivetWeb server on low-priority threads.
 *   GET    /                         dashboard page (embedded)
 *   GET    /api/state                config + schema + media + status
 *   PATCH  /api/config               apply a partial config (JSON)
 *   GET    /api/media                media list
 *   PUT    /api/media?name=FILE      upload (raw body, Content-Length required)
 *   DELETE /api/media/<id>           delete (and remove from settings)
 *   GET    /api/media/<id>/thumb     thumbnail JPEG
 *   GET    /api/status               live status
 *   WS     /ws                       live spectrum + input level, ~15 fps, binary
 * Every request passes the LAN-only checks in access.c first. */
#ifndef VIS_WEB_H
#define VIS_WEB_H

#include "app/status.h"
#include "audio/analyzer.h"
#include "config/config.h"
#include "media/library.h"

typedef struct {
    config_store *store;
    media_lib *media;
    vis_analyzer *analyzer;
    vis_status *status;
    int port;
    const char *platform;   /* "pi" or "mac" */
} web_ctx;

int  web_start(web_ctx *ctx);
void web_stop(void);

#endif
