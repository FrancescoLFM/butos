#include <net/ring.h>
#include <mm/pmm.h>
#include <mm/vmm.h>
#include <libs/string.h>
#include <butos/errno.h>

int ring_alloc(struct ring *r)
{
    uintptr_t frame = pmm_alloc_contig(RING_SIZE / PAGE_SIZE);

    if (frame == 0)
        return -ENOBUFS;
    r->buf = phys_to_virt(frame);
    r->head = r->len = 0;

    return 0;
}

void ring_free(struct ring *r)
{
    if (r->buf != NULL)
        pmm_free_contig(virt_to_phys(r->buf), RING_SIZE / PAGE_SIZE);
    r->buf = NULL;
    r->head = r->len = 0;
}

size_t ring_put(struct ring *r, const void *data, size_t n)
{
    size_t tail, first;

    n = MIN(n, ring_space(r));
    if (n == 0)
        return 0;
    tail = (r->head + r->len) % RING_SIZE;
    first = MIN(n, RING_SIZE - tail);
    memcpy(r->buf + tail, data, first);
    memcpy(r->buf, (const uint8_t *) data + first, n - first);
    r->len += n;

    return n;
}

size_t ring_peek(const struct ring *r, size_t off, void *out, size_t n)
{
    size_t from, first;

    if (off >= r->len)
        return 0;
    n = MIN(n, r->len - off);
    from = (r->head + off) % RING_SIZE;
    first = MIN(n, RING_SIZE - from);
    memcpy(out, r->buf + from, first);
    memcpy((uint8_t *) out + first, r->buf, n - first);

    return n;
}

void ring_drop(struct ring *r, size_t n)
{
    n = MIN(n, r->len);
    r->len -= n;
    r->head = r->len ? (r->head + n) % RING_SIZE : 0;
}
