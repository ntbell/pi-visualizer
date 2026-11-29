/* Background image decoding so the render loop never stalls on a JPEG. */
#ifndef VIS_LOADER_H
#define VIS_LOADER_H

#include <stdint.h>

typedef struct {
    char key[64];           /* caller's identifier (media id) */
    int w, h;
    uint8_t *rgb;           /* w*h*3, free with loader_free_image */
} decoded_image;

typedef struct image_loader image_loader;

image_loader  *loader_create(void);
void           loader_destroy(image_loader *l);
/* Queue a decode (ignored if the same key is already queued). */
void           loader_request(image_loader *l, const char *key, const char *path);
/* A finished decode, or NULL. A failed decode returns an image with rgb == NULL. */
decoded_image *loader_take(image_loader *l);
void           loader_free_image(decoded_image *img);

#endif
