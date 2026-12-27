/*
 * malloc: boundary tag allocator on the brk heap, large blocks with mmap.
 *
 * Every chunk starts with two words: prev_size (size of the previous chunk,
 * valid only while that one is free) and size | flags. User pointers are
 * aligned to ALIGN bytes; chunk sizes are multiples of ALIGN. Free chunks
 * keep a doubly linked list in their payload and live in size bins (exact
 * bins for small sizes, two bins per power of two above). The chunk at the
 * end of the heap ("top") is carved for requests no bin satisfies and grows
 * with sbrk; when brk fails, a new region is mapped with mmap. Requests of
 * MMAP_THRESHOLD or more get their own mapping and are unmapped on free.
 * One lock protects everything: the public functions take it, those that
 * start with "heap_" want it taken.
 */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <errno.h>
#include <unistd.h>
#include <sys/mman.h>
#include "../internal/lock.h"

#define ALIGN           16
#define HDR             (2 * sizeof(size_t))
#define MINCHUNK        ((HDR + 2 * sizeof(void *) + ALIGN - 1) & ~(size_t) (ALIGN - 1))
#define MMAP_THRESHOLD  (256 * 1024)
#define GROW_MIN        (256 * 1024)
#define REGION_MIN      (1024 * 1024)
#define PAGE            4096

#define F_INUSE     1   /* this chunk is allocated */
#define F_PINUSE    2   /* the previous chunk is allocated */
#define F_MMAP      4   /* the chunk has its own mapping */
#define F_MASK      7

#define NBINS       96
#define SMALL_BINS  64  /* exact bins: size / ALIGN < SMALL_BINS */

struct chunk {
    size_t prev_size;
    size_t size;
    struct chunk *next;     /* free chunks only */
    struct chunk *prev;
};

#define CSIZE(c)        ((c)->size & ~(size_t) F_MASK)
#define NEXT(c)         ((struct chunk *) ((char *) (c) + CSIZE(c)))
#define PREV(c)         ((struct chunk *) ((char *) (c) - (c)->prev_size))
#define MEM(c)          ((void *) ((char *) (c) + HDR))
#define CHUNK(p)        ((struct chunk *) ((char *) (p) - HDR))

volatile int __malloc_lock;
static struct chunk *bins[NBINS];
static unsigned int binmap[(NBINS + 31) / 32];
static struct chunk *top;           /* top chunk, size includes the whole tail */
static char *heap_end;              /* end of the region holding top */
static int use_brk = 1;

static size_t request_size(size_t n)
{
    size_t s;

    if (n > SIZE_MAX / 2)
        return 0;
    s = (n + HDR + ALIGN - 1) & ~(size_t) (ALIGN - 1);
    return s < MINCHUNK ? MINCHUNK : s;
}

static int bin_index(size_t size)
{
    size_t q = size / ALIGN;
    int log = 0, idx;

    if (q < SMALL_BINS)
        return (int) q;
    while ((q >> log) > 1)
        log++;
    /* log >= 6 here; two bins per power of two */
    idx = SMALL_BINS + (log - 6) * 2 + (int) ((q >> (log - 1)) & 1);
    return idx < NBINS ? idx : NBINS - 1;
}

static void bin_insert(struct chunk *c)
{
    int i = bin_index(CSIZE(c));

    c->prev = NULL;
    c->next = bins[i];
    if (bins[i])
        bins[i]->prev = c;
    bins[i] = c;
    binmap[i / 32] |= 1u << (i % 32);
}

static void bin_remove(struct chunk *c)
{
    int i = bin_index(CSIZE(c));

    if (c->prev)
        c->prev->next = c->next;
    else
        bins[i] = c->next;
    if (c->next)
        c->next->prev = c->prev;
    if (!bins[i])
        binmap[i / 32] &= ~(1u << (i % 32));
}

/* Marks a free chunk: footer in the next chunk, PINUSE cleared there */
static void set_free(struct chunk *c, size_t size)
{
    struct chunk *n;

    c->size = size | (c->size & F_PINUSE);
    n = NEXT(c);
    n->prev_size = size;
    n->size &= ~(size_t) F_PINUSE;
}

static void abort_corrupt(void)
{
    static const char msg[] = "malloc: heap corruption detected\n";
    write(2, msg, sizeof msg - 1);
    abort();
}

/* Splits `c` (in use, size >= need) leaving the tail free */
static void split(struct chunk *c, size_t need)
{
    size_t size = CSIZE(c);
    struct chunk *rest;

    if (size - need < MINCHUNK)
        return;
    c->size = need | (c->size & (F_PINUSE | F_INUSE));
    rest = NEXT(c);
    rest->size = (size - need) | F_PINUSE;
    {
        struct chunk *n = NEXT(rest);
        if (n == top) {
            /* merge into top */
            top = rest;
            top->size = (CSIZE(rest) + CSIZE(n)) | F_PINUSE;
            return;
        }
        if (!(n->size & F_INUSE)) {
            bin_remove(n);
            rest->size = (CSIZE(rest) + CSIZE(n)) | F_PINUSE;
        }
    }
    set_free(rest, CSIZE(rest));
    bin_insert(rest);
}

/* Takes `need` bytes from the bins, NULL if no free chunk is large enough */
static struct chunk *from_bins(size_t need)
{
    int i = bin_index(need), w;
    struct chunk *c;

    /* the request's own bin may hold smaller chunks (ranged bins) */
    for (c = bins[i]; c; c = c->next)
        if (CSIZE(c) >= need)
            goto found;
    for (i++; i < NBINS; i++) {
        w = i / 32;
        if (!(binmap[w] >> (i % 32))) {
            i = (w + 1) * 32 - 1;
            continue;
        }
        if (bins[i]) {
            c = bins[i];
            goto found;
        }
    }
    return NULL;
found:
    bin_remove(c);
    c->size |= F_INUSE;
    NEXT(c)->size |= F_PINUSE;
    split(c, need);
    return c;
}

/* Makes the top chunk at least `need` bytes (plus a minimum chunk) */
static int grow_top(size_t need)
{
    size_t want = need + MINCHUNK;
    size_t have = top ? CSIZE(top) : 0;
    size_t inc;
    char *p;

    if (have >= want)
        return 1;
    if (use_brk) {
        inc = want - have;
        if (inc < GROW_MIN)
            inc = GROW_MIN;
        inc = (inc + PAGE - 1) & ~(size_t) (PAGE - 1);
        if (!top) {
            /* align the first chunk so that MEM() is ALIGN aligned */
            char *cur = sbrk(0);
            size_t pad = (ALIGN - (((uintptr_t) cur + HDR) % ALIGN)) % ALIGN;
            if (cur != (char *) -1 && sbrk((intptr_t) (pad + inc)) != (void *) -1) {
                top = (struct chunk *) (cur + pad);
                top->prev_size = 0;
                top->size = inc | F_PINUSE;
                heap_end = cur + pad + inc;
                return 1;
            }
        } else if ((p = sbrk((intptr_t) inc)) != (char *) -1) {
            if (p == heap_end) {
                top->size += inc;
                heap_end += inc;
                return 1;
            }
            /* someone else moved the break: use the new space as a new region */
            sbrk(-(intptr_t) inc);
        }
        use_brk = 0;
    }
    /* new region from mmap; the old top becomes a free chunk */
    inc = want + ALIGN + HDR;
    if (inc < REGION_MIN)
        inc = REGION_MIN;
    inc = (inc + PAGE - 1) & ~(size_t) (PAGE - 1);
    p = mmap(NULL, inc, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED)
        return 0;
    if (top) {
        size_t old = CSIZE(top);
        if (old >= MINCHUNK + HDR * 2) {
            /* leave a fence post at the end of the old region */
            struct chunk *fence;
            size_t fsize = (HDR + ALIGN - 1) & ~(size_t) (ALIGN - 1);
            size_t freesz = old - fsize;
            if (freesz >= MINCHUNK) {
                top->size = freesz | (top->size & F_PINUSE);
                fence = NEXT(top);
                fence->size = fsize | F_INUSE;
                fence->prev_size = freesz;
                top->size &= ~(size_t) F_INUSE;
                bin_insert(top);
            } else {
                top->size |= F_INUSE;
            }
        } else {
            top->size |= F_INUSE;  /* too small to reuse: leaked */
        }
    }
    {
        size_t pad = (ALIGN - (((uintptr_t) p + HDR) % ALIGN)) % ALIGN;
        top = (struct chunk *) (p + pad);
        top->prev_size = 0;
        /* keep room for a fence post at the end */
        top->size = ((inc - pad - HDR) & ~(size_t) (ALIGN - 1)) | F_PINUSE;
        heap_end = (char *) top + CSIZE(top);
    }
    return 1;
}

static void *mmap_chunk(size_t need, size_t align)
{
    size_t len = (need + align + PAGE - 1) & ~(size_t) (PAGE - 1);
    char *p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    size_t off;
    struct chunk *c;

    if (p == MAP_FAILED)
        return NULL;
    off = (align - (((uintptr_t) p + HDR) % align)) % align;
    c = (struct chunk *) (p + off);
    c->prev_size = off;                 /* offset from the mapping start */
    c->size = (len - off) | F_MMAP | F_INUSE;
    return MEM(c);
}

static void *heap_malloc(size_t n)
{
    size_t need = request_size(n);
    struct chunk *c;

    if (!need) {
        errno = ENOMEM;
        return NULL;
    }
    if (need >= MMAP_THRESHOLD) {
        void *p = mmap_chunk(need, ALIGN);
        if (p)
            return p;
    }
    if ((c = from_bins(need)))
        return MEM(c);
    if (!grow_top(need)) {
        errno = ENOMEM;
        return NULL;
    }
    c = top;
    {
        size_t tsize = CSIZE(top);
        top = (struct chunk *) ((char *) c + need);
        top->size = (tsize - need) | F_PINUSE;
        c->size = need | F_INUSE | (c->size & F_PINUSE);
    }
    return MEM(c);
}

static void heap_free(void *p)
{
    struct chunk *c, *n;
    size_t size;

    if (!p)
        return;
    c = CHUNK(p);
    if ((c->size & (F_INUSE | F_MMAP)) == (F_INUSE | F_MMAP)) {
        munmap((char *) c - c->prev_size, CSIZE(c) + c->prev_size);
        return;
    }
    if (!(c->size & F_INUSE) || ((uintptr_t) p % ALIGN))
        abort_corrupt();
    size = CSIZE(c);
    c->size &= ~(size_t) F_INUSE;
    if (!(c->size & F_PINUSE)) {
        struct chunk *pc = PREV(c);
        if (CSIZE(pc) != c->prev_size || (pc->size & F_INUSE))
            abort_corrupt();
        bin_remove(pc);
        size += CSIZE(pc);
        pc->size = size | (pc->size & F_PINUSE);
        c = pc;
    }
    n = (struct chunk *) ((char *) c + size);
    if (n == top) {
        top = c;
        top->size = (size + CSIZE(n)) | (c->size & F_PINUSE);
        return;
    }
    if (!(n->size & F_INUSE)) {
        bin_remove(n);
        size += CSIZE(n);
    }
    c->size = size | (c->size & F_PINUSE);
    set_free(c, size);
    bin_insert(c);
}

void *malloc(size_t n)
{
    void *p;

    LOCK(&__malloc_lock);
    p = heap_malloc(n);
    UNLOCK(&__malloc_lock);
    return p;
}

void free(void *p)
{
    if (!p)
        return;
    LOCK(&__malloc_lock);
    heap_free(p);
    UNLOCK(&__malloc_lock);
}

void *calloc(size_t m, size_t n)
{
    void *p;

    if (n && m > SIZE_MAX / n) {
        errno = ENOMEM;
        return NULL;
    }
    p = malloc(m * n);
    if (p) {
        struct chunk *c = CHUNK(p);
        /* fresh mappings are already zero */
        if (!(c->size & F_MMAP))
            memset(p, 0, m * n);
    }
    return p;
}

size_t malloc_usable_size(void *p)
{
    if (!p)
        return 0;
    return CSIZE(CHUNK(p)) - HDR;
}

static void *heap_realloc(void *p, size_t n)
{
    struct chunk *c;
    size_t need, size;
    void *q;

    if (!p)
        return heap_malloc(n);
    if (!n) {
        heap_free(p);
        return NULL;
    }
    need = request_size(n);
    if (!need) {
        errno = ENOMEM;
        return NULL;
    }
    c = CHUNK(p);
    size = CSIZE(c);
    if (c->size & F_MMAP) {
        if (need <= size && need > size / 4)
            return p;
    } else {
        if (need <= size) {
            split(c, need);
            return p;
        }
        {
            struct chunk *nx = NEXT(c);
            if (nx == top && size + CSIZE(top) >= need + MINCHUNK) {
                size_t tsize = CSIZE(top) + size - need;
                c->size = need | (c->size & (F_PINUSE | F_INUSE));
                top = NEXT(c);
                top->size = tsize | F_PINUSE;
                return p;
            }
            if (nx != top && !(nx->size & F_INUSE) &&
                size + CSIZE(nx) >= need) {
                bin_remove(nx);
                c->size += CSIZE(nx);
                NEXT(c)->size |= F_PINUSE;
                split(c, need);
                return p;
            }
            if (nx == top && grow_top(need - size) && NEXT(c) == top &&
                size + CSIZE(top) >= need + MINCHUNK) {
                size_t tsize = CSIZE(top) + size - need;
                c->size = need | (c->size & (F_PINUSE | F_INUSE));
                top = NEXT(c);
                top->size = tsize | F_PINUSE;
                return p;
            }
        }
    }
    q = heap_malloc(n);
    if (!q)
        return NULL;
    memcpy(q, p, (size - HDR) < n ? (size - HDR) : n);
    heap_free(p);
    return q;
}

void *realloc(void *p, size_t n)
{
    LOCK(&__malloc_lock);
    p = heap_realloc(p, n);
    UNLOCK(&__malloc_lock);
    return p;
}

void *reallocarray(void *p, size_t m, size_t n)
{
    if (n && m > SIZE_MAX / n) {
        errno = ENOMEM;
        return NULL;
    }
    return realloc(p, m * n);
}

static int heap_memalign(void **res, size_t align, size_t n)
{
    size_t need;
    char *p;
    struct chunk *c, *a;

    if (align < sizeof(void *) || (align & (align - 1)))
        return EINVAL;
    if (align <= ALIGN) {
        if (!(*res = heap_malloc(n)))
            return ENOMEM;
        return 0;
    }
    need = request_size(n);
    if (!need || need > SIZE_MAX - align - MINCHUNK)
        return ENOMEM;
    if (need >= MMAP_THRESHOLD) {
        if (!(*res = mmap_chunk(need, align)))
            return ENOMEM;
        return 0;
    }
    p = heap_malloc(need + align + MINCHUNK);
    if (!p)
        return ENOMEM;
    c = CHUNK(p);
    if ((uintptr_t) p % align == 0) {
        split(c, need);
        *res = p;
        return 0;
    }
    {
        uintptr_t m = ((uintptr_t) p + align - 1) & ~(uintptr_t) (align - 1);
        if (m - (uintptr_t) p < MINCHUNK)
            m += align;
        a = CHUNK((void *) m);
    }
    if (c->size & F_MMAP) {
        size_t off = (size_t) ((char *) a - (char *) c);
        a->prev_size = c->prev_size + off;
        a->size = (CSIZE(c) - off) | F_MMAP | F_INUSE;
        *res = MEM(a);
        return 0;
    }
    {
        size_t lead = (size_t) ((char *) a - (char *) c);
        size_t total = CSIZE(c);
        a->size = (total - lead) | F_INUSE;
        c->size = lead | F_INUSE | (c->size & F_PINUSE);
        /* `a` follows an in-use chunk, so freeing `c` coalesces correctly */
        a->size |= F_PINUSE;
        heap_free(MEM(c));
        split(a, need);
        *res = MEM(a);
    }
    return 0;
}

int posix_memalign(void **res, size_t align, size_t n)
{
    int err;

    LOCK(&__malloc_lock);
    err = heap_memalign(res, align, n);
    UNLOCK(&__malloc_lock);
    return err;
}

void *aligned_alloc(size_t align, size_t n)
{
    void *p;
    int e = posix_memalign(&p, align < sizeof(void *) ? sizeof(void *) : align, n);

    if (e) {
        errno = e;
        return NULL;
    }
    return p;
}

void *memalign(size_t align, size_t n)
{
    return aligned_alloc(align, n);
}

void *valloc(size_t n)
{
    return aligned_alloc(PAGE, n);
}
