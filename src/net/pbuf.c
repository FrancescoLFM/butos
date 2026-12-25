#include <net/pbuf.h>
#include <arch/cpu.h>
#include <arch/panic.h>
#include <mm/kheap.h>
#include <libs/string.h>

/* Nearly every packet fits in a small buffer: those freed are kept for reuse */
#define SMALL_SIZE      (PBUF_HEADROOM + 1536)
#define CACHE_MAX       512

static struct pbuf *cache;
static int cached;

struct pbuf *pbuf_alloc(size_t n)
{
    size_t size = MAX(PBUF_HEADROOM + n, (size_t) SMALL_SIZE);
    struct pbuf *p = NULL;

    if (size == SMALL_SIZE) {
        uint32_t flags = irq_save();

        p = cache;
        if (p != NULL) {
            cache = p->next;
            cached--;
        }
        irq_restore(flags);
    }
    if (p == NULL)
        p = kalloc(sizeof(*p) + size);
    if (p == NULL)
        return NULL;
    memset(p, 0, sizeof(*p));
    p->size = size;
    p->data = p->buf + PBUF_HEADROOM;
    p->len = n;

    return p;
}

void pbuf_free(struct pbuf *p)
{
    if (p == NULL)
        return;
    if (p->size == SMALL_SIZE) {
        uint32_t flags = irq_save();
        int keep = cached < CACHE_MAX;

        if (keep) {
            p->next = cache;
            cache = p;
            cached++;
        }
        irq_restore(flags);
        if (keep)
            return;
    }
    kfree(p);
}

void pbuf_free_list(struct pbuf *p)
{
    while (p != NULL) {
        struct pbuf *next = p->next;

        pbuf_free(p);
        p = next;
    }
}

struct pbuf *pbuf_copy(const struct pbuf *p)
{
    struct pbuf *c;
    /* The header the input path stripped comes along */
    size_t hdr = p->iphdr != NULL && p->iphdr < p->data ? (size_t) (p->data - p->iphdr) : 0;

    c = pbuf_alloc(p->len);
    if (c == NULL)
        return NULL;
    memcpy(c->data - hdr, p->data - hdr, hdr + p->len);
    c->ifp = p->ifp;
    c->iphdr = p->iphdr != NULL ? c->data - hdr : NULL;
    c->broadcast = p->broadcast;
    c->saddr = p->saddr;
    c->sport = p->sport;

    return c;
}

void *pbuf_push(struct pbuf *p, size_t n)
{
    KASSERT((size_t) (p->data - p->buf) >= n);
    p->data -= n;
    p->len += n;

    return p->data;
}

void pbuf_pull(struct pbuf *p, size_t n)
{
    KASSERT(p->len >= n);
    p->data += n;
    p->len -= n;
}
