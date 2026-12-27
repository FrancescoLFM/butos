#ifndef NET_RING_H
#define NET_RING_H

#include <include/def.h>

/* Byte queue of a stream socket */
#define RING_SIZE   (64 * 1024)

struct ring {
    uint8_t *buf;           /* RING_SIZE bytes, NULL until ring_alloc */
    size_t head;            /* oldest byte */
    size_t len;             /* bytes stored */
};

int ring_alloc(struct ring *r);
void ring_free(struct ring *r);
/* Appends up to n bytes, returns how many fit */
size_t ring_put(struct ring *r, const void *data, size_t n);
/* Copies up to n bytes starting off bytes after the oldest one, without removing them */
size_t ring_peek(const struct ring *r, size_t off, void *out, size_t n);
/* Removes the n oldest bytes */
void ring_drop(struct ring *r, size_t n);

static force_inline size_t ring_space(const struct ring *r)
{
    return r->buf != NULL ? RING_SIZE - r->len : 0;
}

#endif
