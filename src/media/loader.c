#include "media/loader.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_image.h"

#define QMAX 8

typedef struct { char key[64]; char path[640]; } request;

struct image_loader {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t wake;
    request q[QMAX];
    int qn;
    decoded_image *done[QMAX];
    int dn;
    int quit;
};

static void *loader_main(void *arg)
{
    image_loader *l = arg;
    for (;;) {
        pthread_mutex_lock(&l->lock);
        while (!l->quit && l->qn == 0)
            pthread_cond_wait(&l->wake, &l->lock);
        if (l->quit) {
            pthread_mutex_unlock(&l->lock);
            return NULL;
        }
        request r = l->q[0];
        memmove(l->q, l->q + 1, sizeof l->q[0] * (size_t)--l->qn);
        pthread_mutex_unlock(&l->lock);

        decoded_image *img = calloc(1, sizeof *img);
        if (!img) continue;
        snprintf(img->key, sizeof img->key, "%s", r.key);
        int n;
        img->rgb = stbi_load(r.path, &img->w, &img->h, &n, 3);
        if (!img->rgb)
            fprintf(stderr, "loader: cannot decode %s\n", r.path);

        pthread_mutex_lock(&l->lock);
        if (l->dn == QMAX) {            /* nobody is collecting: drop the oldest */
            loader_free_image(l->done[0]);
            memmove(l->done, l->done + 1, sizeof l->done[0] * (QMAX - 1));
            l->dn--;
        }
        l->done[l->dn++] = img;
        pthread_mutex_unlock(&l->lock);
    }
}

image_loader *loader_create(void)
{
    image_loader *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    pthread_mutex_init(&l->lock, NULL);
    pthread_cond_init(&l->wake, NULL);
    if (pthread_create(&l->thread, NULL, loader_main, l) != 0) {
        free(l);
        return NULL;
    }
    return l;
}

void loader_destroy(image_loader *l)
{
    if (!l) return;
    pthread_mutex_lock(&l->lock);
    l->quit = 1;
    pthread_cond_signal(&l->wake);
    pthread_mutex_unlock(&l->lock);
    pthread_join(l->thread, NULL);
    for (int i = 0; i < l->dn; i++)
        loader_free_image(l->done[i]);
    free(l);
}

void loader_request(image_loader *l, const char *key, const char *path)
{
    pthread_mutex_lock(&l->lock);
    for (int i = 0; i < l->qn; i++)
        if (strcmp(l->q[i].key, key) == 0) {
            pthread_mutex_unlock(&l->lock);
            return;
        }
    if (l->qn == QMAX) {
        memmove(l->q, l->q + 1, sizeof l->q[0] * (QMAX - 1));
        l->qn--;
    }
    snprintf(l->q[l->qn].key, sizeof l->q[0].key, "%s", key);
    snprintf(l->q[l->qn].path, sizeof l->q[0].path, "%s", path);
    l->qn++;
    pthread_cond_signal(&l->wake);
    pthread_mutex_unlock(&l->lock);
}

decoded_image *loader_take(image_loader *l)
{
    pthread_mutex_lock(&l->lock);
    decoded_image *img = NULL;
    if (l->dn > 0) {
        img = l->done[0];
        memmove(l->done, l->done + 1, sizeof l->done[0] * (size_t)--l->dn);
    }
    pthread_mutex_unlock(&l->lock);
    return img;
}

void loader_free_image(decoded_image *img)
{
    if (!img) return;
    stbi_image_free(img->rgb);
    free(img);
}
