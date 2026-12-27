#include <libs/random.h>
#include <libs/blake2s.h>
#include <libs/chacha20.h>
#include <libs/print.h>
#include <libs/string.h>
#include <arch/cpu.h>
#include <arch/pit.h>

#define RESEED_TICKS    (5 * BUTOS_HZ)
/* Jitter: samples wanted (each is worth much less than a bit), and tried */
#define JITTER_WANTED   2048
#define JITTER_TRIES    65536

#define CPUID_TSC       0x00000010      /* EDX */
#define CPUID_RDRAND    0x40000000      /* ECX */

static struct blake2s pool;
static uint8_t key[CHACHA20_KEY];
static uint32_t last_reseed;
static int has_tsc, has_rdrand;

/* Events wait here: hashing each one inside its interrupt would be slow */
static uint32_t events[16];
static unsigned nevents;

/* memset that the compiler can't drop */
static void wipe(void *p, size_t n)
{
    memset(p, 0, n);
    __asm__ __volatile__ ("" : : "r"(p) : "memory");
}

static uint64_t rdtsc(void)
{
    uint32_t lo, hi;

    if (!has_tsc)
        return ticks;
    __asm__ __volatile__ ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t) hi << 32) | lo;
}

static int rdrand(uint32_t *v)
{
    uint8_t ok = 0;

    /* The instruction may have nothing ready: Intel suggests ten attempts */
    for (int i = 0; has_rdrand && i < 10 && !ok; i++)
        __asm__ __volatile__ ("rdrand %0 \n setc %1" : "=r"(*v), "=qm"(ok) : : "cc");
    return ok;
}

/* New key from the pool, the old key and the CPU. Interrupts disabled */
static void reseed(void)
{
    struct {
        uint8_t pool[BLAKE2S_SIZE], key[CHACHA20_KEY];
        uint32_t cpu[8];
        uint64_t tsc;
        uint8_t use;
    } __packed in;
    struct blake2s h;
    uint8_t out[BLAKE2S_SIZE];

    memset(&in, 0, sizeof(in));
    blake2s_update(&pool, events, sizeof(events));
    blake2s_final(&pool, in.pool);
    memcpy(in.key, key, sizeof(key));
    for (int i = 0; i < 8; i++) {
        uint32_t v;

        if (rdrand(&v))
            in.cpu[i] = v;
    }
    in.tsc = rdtsc();
    /* Two independent results: the key, and what the pool starts from again */
    for (in.use = 0; in.use < 2; in.use++) {
        blake2s_init(&h);
        blake2s_update(&h, &in, sizeof(in));
        blake2s_final(&h, out);
        if (in.use == 0) {
            memcpy(key, out, sizeof(key));
        } else {
            blake2s_init(&pool);
            blake2s_update(&pool, out, sizeof(out));
        }
    }
    last_reseed = ticks;
    wipe(&in, sizeof(in));
    wipe(&h, sizeof(h));
    wipe(out, sizeof(out));
}

/*
 * How long the same work takes changes with caches, buses and, in a virtual
 * machine, with everything that happens on the host. All the times go in the
 * pool; only those with nothing regular about them (time, its change and the
 * change of its change all different from before) are counted.
 */
static int collect_jitter(void)
{
    static volatile uint8_t area[4096];
    uint64_t prev = rdtsc();
    int64_t delta, delta2, last = 0, last2 = 0;
    unsigned pos = 0;
    int good = 0;

    for (int i = 0; i < JITTER_TRIES && good < JITTER_WANTED; i++) {
        uint64_t now;

        for (int j = 0; j < 64; j++) {
            pos = (pos + 67 + (area[pos] & 63)) % sizeof(area);
            area[pos] = (uint8_t) (area[pos] + j + 1);
        }
        now = rdtsc();
        delta = (int64_t) (now - prev);
        delta2 = delta - last;
        if (delta != 0 && delta2 != 0 && delta2 != last2)
            good++;
        blake2s_update(&pool, &now, sizeof(now));
        prev = now;
        last = delta;
        last2 = delta2;
    }

    return good;
}

void random_init(void)
{
    uint32_t a = 1, b, c, d, flags = irq_save();
    int64_t now = time_now();
    int good;

    __asm__ __volatile__ ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    has_tsc = (d & CPUID_TSC) != 0;
    has_rdrand = (c & CPUID_RDRAND) != 0 && b != 0;
    blake2s_init(&pool);
    blake2s_update(&pool, &now, sizeof(now));
    good = has_tsc ? collect_jitter() : 0;
    reseed();
    irq_restore(flags);

    if (good < JITTER_WANTED && !has_rdrand)
        printk("random: WARNING, no good source at boot (jitter %d of %d, no RDRAND): numbers may be "
               "predictable\n", good, JITTER_WANTED);
}

void random_bytes(void *buf, size_t n)
{
    uint8_t block[CHACHA20_BLOCK], *out = buf;
    uint32_t flags = irq_save();

    if (ticks - last_reseed >= RESEED_TICKS)
        reseed();
    /* Half of a block replaces the key, so what was generated before can't be
       computed again; the other half is the key of this request alone */
    chacha20_block(key, 0, block);
    memcpy(key, block, sizeof(key));
    irq_restore(flags);

    memcpy(block, block + CHACHA20_KEY, CHACHA20_KEY);
    for (uint32_t i = 0; n > 0; i++) {
        uint8_t stream[CHACHA20_BLOCK];
        size_t k = n < sizeof(stream) ? n : sizeof(stream);

        chacha20_block(block, i, stream);
        memcpy(out, stream, k);
        wipe(stream, sizeof(stream));
        out += k;
        n -= k;
    }
    wipe(block, sizeof(block));
}

uint32_t random_next(void)
{
    uint32_t r;

    random_bytes(&r, sizeof(r));
    return r;
}

void random_mix(const void *data, size_t n)
{
    uint32_t flags = irq_save();

    blake2s_update(&pool, data, n);
    irq_restore(flags);
}

void random_event(uint32_t what)
{
    uint32_t flags = irq_save(), t = (uint32_t) rdtsc();

    events[nevents] = ((events[nevents] << 7) | (events[nevents] >> 25)) ^ t ^ (what << 24);
    nevents = (nevents + 1) % ARR_SIZE(events);
    if (nevents == 0)
        blake2s_update(&pool, events, sizeof(events));
    irq_restore(flags);
}
