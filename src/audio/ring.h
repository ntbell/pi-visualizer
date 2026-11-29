/* Single-producer / single-consumer lock-free float ring buffer.
 * The audio capture side writes, the analysis thread reads. No locks, so the
 * producer is safe to call from a real-time audio callback. */
#ifndef VIS_RING_H
#define VIS_RING_H

#include <stdatomic.h>
#include <stddef.h>

typedef struct {
    float *buf;
    size_t cap;                 /* power of two */
    _Atomic size_t head;        /* total samples written */
    _Atomic size_t tail;        /* total samples read */
    _Atomic size_t dropped;     /* samples discarded because the ring was full */
} vis_ring;

int    ring_init(vis_ring *r, size_t capacity_pow2);
void   ring_free(vis_ring *r);
size_t ring_write(vis_ring *r, const float *src, size_t n);  /* producer only */
size_t ring_read(vis_ring *r, float *dst, size_t n);         /* consumer only */
size_t ring_available(vis_ring *r);                          /* readable samples */

#endif
