#include "audio/ring.h"

#include <stdlib.h>
#include <string.h>

int ring_init(vis_ring *r, size_t cap)
{
    if (cap == 0 || (cap & (cap - 1)) != 0)
        return -1;
    r->buf = calloc(cap, sizeof(float));
    if (!r->buf)
        return -1;
    r->cap = cap;
    atomic_init(&r->head, 0);
    atomic_init(&r->tail, 0);
    atomic_init(&r->dropped, 0);
    return 0;
}

void ring_free(vis_ring *r)
{
    free(r->buf);
    r->buf = NULL;
}

size_t ring_available(vis_ring *r)
{
    size_t head = atomic_load_explicit(&r->head, memory_order_acquire);
    size_t tail = atomic_load_explicit(&r->tail, memory_order_acquire);
    return head - tail;
}

size_t ring_write(vis_ring *r, const float *src, size_t n)
{
    size_t head = atomic_load_explicit(&r->head, memory_order_relaxed);
    size_t tail = atomic_load_explicit(&r->tail, memory_order_acquire);
    size_t space = r->cap - (head - tail);
    size_t todo = n < space ? n : space;
    size_t mask = r->cap - 1;

    size_t first = r->cap - (head & mask);
    if (first > todo)
        first = todo;
    memcpy(r->buf + (head & mask), src, first * sizeof(float));
    memcpy(r->buf, src + first, (todo - first) * sizeof(float));

    atomic_store_explicit(&r->head, head + todo, memory_order_release);
    if (todo < n)
        atomic_fetch_add_explicit(&r->dropped, n - todo, memory_order_relaxed);
    return todo;
}

size_t ring_read(vis_ring *r, float *dst, size_t n)
{
    size_t tail = atomic_load_explicit(&r->tail, memory_order_relaxed);
    size_t head = atomic_load_explicit(&r->head, memory_order_acquire);
    size_t avail = head - tail;
    size_t todo = n < avail ? n : avail;
    size_t mask = r->cap - 1;

    size_t first = r->cap - (tail & mask);
    if (first > todo)
        first = todo;
    memcpy(dst, r->buf + (tail & mask), first * sizeof(float));
    memcpy(dst + first, r->buf, (todo - first) * sizeof(float));

    atomic_store_explicit(&r->tail, tail + todo, memory_order_release);
    return todo;
}
