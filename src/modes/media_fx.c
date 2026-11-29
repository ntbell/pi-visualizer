/* Media modes: Video FX, Image FX, Slideshow FX. All draw through the effect
 * stack (render/effects.c). Media comes from the library by id. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "media/library.h"
#include "media/loader.h"
#include "media/video.h"
#include "modes/modes.h"
#include "render/effects.h"

static GLuint rgb_texture(const decoded_image *img)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, img->w, img->h, 0, GL_RGB, GL_UNSIGNED_BYTE, img->rgb);
    return t;
}

/* ----------------------------------------------------------------- video -- */

typedef struct {
    fx_renderer *fx;
    video *v;
    char id[MEDIA_ID_MAX];
    int failed;
} video_state;

static int video_init(void **st, render_ctx *rc)
{
    video_state *s = calloc(1, sizeof *s);
    if (!s || !(s->fx = fx_create())) {
        free(s);
        return -1;
    }
    *st = s;
    return 0;
}

static void video_draw(void *st, render_ctx *rc)
{
    video_state *s = st;
    const char *want = rc->cfg->media.video;
    if (strcmp(want, s->id) != 0) {
        video_close(s->v);
        s->v = NULL;
        s->failed = 0;
        snprintf(s->id, sizeof s->id, "%s", want);
    }
    if (!s->v && !s->failed && s->id[0] && rc->media) {
        char path[700];
        if (media_file_path(rc->media, s->id, path, sizeof path) == 0) {
            s->v = video_open(path);
            s->failed = s->v == NULL;
        }
    }
    fx_source src = { 0 };
    if (s->v)
        src.tex = video_frame(s->v, rc->dt, rc_param(rc, MODE_VIDEO_FX, "speed"), &src.w, &src.h, &src.external);
    fx_draw(s->fx, rc, &src, NULL, 0, 0, (int)rc_param(rc, MODE_VIDEO_FX, "fit"), 0);
}

static void video_destroy(void *st)
{
    video_state *s = st;
    video_close(s->v);
    fx_destroy(s->fx);
    free(s);
}

/* ----------------------------------------------------------------- image -- */

typedef struct {
    fx_renderer *fx;
    image_loader *ld;
    char id[MEDIA_ID_MAX];
    GLuint tex;
    int w, h;
} image_state;

static int image_init(void **st, render_ctx *rc)
{
    image_state *s = calloc(1, sizeof *s);
    if (!s || !(s->fx = fx_create()) || !(s->ld = loader_create())) {
        if (s) fx_destroy(s->fx);
        free(s);
        return -1;
    }
    *st = s;
    return 0;
}

static void image_draw(void *st, render_ctx *rc)
{
    image_state *s = st;
    const char *want = rc->cfg->media.image;
    if (strcmp(want, s->id) != 0) {
        snprintf(s->id, sizeof s->id, "%s", want);
        char path[700];
        if (s->id[0] && rc->media && media_file_path(rc->media, s->id, path, sizeof path) == 0)
            loader_request(s->ld, s->id, path);
        if (!s->id[0] && s->tex) {
            glDeleteTextures(1, &s->tex);
            s->tex = 0;
        }
    }
    decoded_image *img;
    while ((img = loader_take(s->ld))) {
        if (img->rgb && strcmp(img->key, s->id) == 0) {
            if (s->tex) glDeleteTextures(1, &s->tex);
            s->tex = rgb_texture(img);
            s->w = img->w;
            s->h = img->h;
        }
        loader_free_image(img);
    }
    fx_source src = { s->tex, 0, s->w, s->h };
    fx_draw(s->fx, rc, &src, NULL, 0, 0, (int)rc_param(rc, MODE_IMAGE_FX, "fit"),
            rc_param(rc, MODE_IMAGE_FX, "drift"));
}

static void image_destroy(void *st)
{
    image_state *s = st;
    if (s->tex) glDeleteTextures(1, &s->tex);
    loader_destroy(s->ld);
    fx_destroy(s->fx);
    free(s);
}

/* ------------------------------------------------------------- slideshow -- */

typedef struct {
    fx_renderer *fx;
    image_loader *ld;
    char list[MAX_SLIDESHOW][MEDIA_ID_MAX];
    int n, pos;
    fx_source slot[2];          /* [cur] showing, [cur^1] next */
    char slot_id[2][MEDIA_ID_MAX];
    int cur, have_cur, have_next;
    float shown_for, trans;     /* trans < 0: no transition running */
    uint32_t last_onsets;
} slide_state;

static int slide_init(void **st, render_ctx *rc)
{
    slide_state *s = calloc(1, sizeof *s);
    if (!s || !(s->fx = fx_create()) || !(s->ld = loader_create())) {
        if (s) fx_destroy(s->fx);
        free(s);
        return -1;
    }
    s->trans = -1;
    *st = s;
    return 0;
}

static void slide_clear(slide_state *s)
{
    for (int i = 0; i < 2; i++) {
        if (s->slot[i].tex) glDeleteTextures(1, &s->slot[i].tex);
        memset(&s->slot[i], 0, sizeof s->slot[i]);
        s->slot_id[i][0] = 0;
    }
    s->have_cur = s->have_next = 0;
    s->trans = -1;
    s->shown_for = 0;
}

static void request(slide_state *s, render_ctx *rc, const char *id)
{
    char path[700];
    if (rc->media && media_file_path(rc->media, id, path, sizeof path) == 0)
        loader_request(s->ld, id, path);
}

static void slide_draw(void *st, render_ctx *rc)
{
    slide_state *s = st;
    const vis_config *c = rc->cfg;

    /* Rebuild when the configured list changes. */
    int changed = c->media.nslideshow != s->n;
    for (int i = 0; !changed && i < s->n; i++)
        changed = strcmp(c->media.slideshow[i], s->list[i]) != 0;
    if (changed) {
        s->n = c->media.nslideshow;
        memcpy(s->list, c->media.slideshow, sizeof s->list);
        s->pos = 0;
        slide_clear(s);
        if (s->n > 0) request(s, rc, s->list[0]);
        if (s->n > 1) request(s, rc, s->list[1]);
    }

    decoded_image *img;
    while ((img = loader_take(s->ld))) {
        if (img->rgb && s->n > 0) {
            const char *cur_id = s->list[s->pos % s->n];
            const char *next_id = s->list[(s->pos + 1) % s->n];
            int target = -1;
            if (!s->have_cur && strcmp(img->key, cur_id) == 0) target = s->cur;
            else if (!s->have_next && s->n > 1 && strcmp(img->key, next_id) == 0) target = s->cur ^ 1;
            if (target >= 0) {
                if (s->slot[target].tex) glDeleteTextures(1, &s->slot[target].tex);
                s->slot[target] = (fx_source){ rgb_texture(img), 0, img->w, img->h };
                snprintf(s->slot_id[target], MEDIA_ID_MAX, "%s", img->key);
                if (target == s->cur) { s->have_cur = 1; s->shown_for = 0; }
                else s->have_next = 1;
            }
        }
        loader_free_image(img);
    }

    float hold = rc_param(rc, MODE_SLIDESHOW, "hold");
    float tlen = rc_param(rc, MODE_SLIDESHOW, "transition_s");
    int on_beat = rc_param(rc, MODE_SLIDESHOW, "on_beat") != 0;
    int beat = rc->af->onsets[VIS_GROUP_BASS] != s->last_onsets;
    s->last_onsets = rc->af->onsets[VIS_GROUP_BASS];
    s->shown_for += rc->dt;

    if (s->trans < 0 && s->have_cur && s->have_next && s->shown_for >= hold &&
        (!on_beat || beat || s->shown_for >= hold + 4.0f))
        s->trans = 0;
    if (s->trans >= 0) {
        s->trans += rc->dt / tlen;
        if (s->trans >= 1.0f) {
            s->cur ^= 1;
            s->pos = (s->pos + 1) % s->n;
            s->have_next = 0;
            s->shown_for = 0;
            s->trans = -1;
            if (s->n > 1) request(s, rc, s->list[(s->pos + 1) % s->n]);
        }
    }

    float mix = s->trans >= 0 ? s->trans : 0;
    fx_draw(s->fx, rc, &s->slot[s->cur], s->trans >= 0 ? &s->slot[s->cur ^ 1] : NULL,
            mix * mix * (3 - 2 * mix), (int)rc_param(rc, MODE_SLIDESHOW, "transition"),
            (int)rc_param(rc, MODE_SLIDESHOW, "fit"), 0.3f);
}

static void slide_destroy(void *st)
{
    slide_state *s = st;
    slide_clear(s);
    loader_destroy(s->ld);
    fx_destroy(s->fx);
    free(s);
}

const mode_impl MODE_VIDEO_IMPL = { video_init, video_draw, video_destroy };
const mode_impl MODE_IMAGE_IMPL = { image_init, image_draw, image_destroy };
const mode_impl MODE_SLIDESHOW_IMPL = { slide_init, slide_draw, slide_destroy };
