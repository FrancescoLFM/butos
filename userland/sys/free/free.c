/*
 * free - display the amount of free and used memory
 *
 *   free [-b | -k | -m | -g | -h] [-t]
 *
 * Reads /proc/meminfo (MemTotal, MemFree, MemAvailable, Buffers, Cached,
 * SwapTotal, SwapFree); without it uses the butos meminfo system call.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/butos.h>

#include "sysutil.h"

static int unit_shift;          /* bytes >> shift; -1 = human */
static const char *unit_name = "k";

static void usage(void)
{
    fprintf(stderr, "Usage: free [-b|-k|-m|-g|-h] [-t]\n");
    exit(2);
}

static void field(long long kb)
{
    char buf[32];

    if (kb < 0)
        kb = 0;
    if (unit_shift < 0)
        printf(" %11s", human_size((unsigned long long) kb * 1024, buf, sizeof(buf)));
    else
        printf(" %11llu", ((unsigned long long) kb * 1024) >> unit_shift);
}

int main(int argc, char **argv)
{
    long long total, mfree, avail, buffers, cached, stotal, sfree;
    int show_total = 0;
    char *text;

    unit_shift = 10;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (strcmp(a, "--help") == 0 || a[0] != '-')
            usage();
        for (a++; *a; a++)
            switch (*a) {
            case 'b': unit_shift = 0; unit_name = "b"; break;
            case 'k': unit_shift = 10; break;
            case 'm': unit_shift = 20; break;
            case 'g': unit_shift = 30; break;
            case 'h': unit_shift = -1; break;
            case 't': show_total = 1; break;
            case 'w': break;
            default: usage();
            }
    }
    (void) unit_name;
    text = read_file("/proc/meminfo", NULL);
    if (text != NULL && (total = proc_kb(text, "MemTotal")) >= 0) {
        mfree = proc_kb(text, "MemFree");
        avail = proc_kb(text, "MemAvailable");
        buffers = proc_kb(text, "Buffers");
        cached = proc_kb(text, "Cached");
        stotal = proc_kb(text, "SwapTotal");
        sfree = proc_kb(text, "SwapFree");
        if (avail < 0)
            avail = mfree;
    } else {
        struct butos_meminfo mi;

        if (butos_meminfo(&mi) < 0) {
            perror("free: /proc/meminfo");
            return 1;
        }
        total = (long long) mi.total_kb;
        mfree = avail = (long long) mi.free_kb;
        buffers = cached = 0;
        stotal = sfree = 0;
    }
    free(text);
    if (buffers < 0)
        buffers = 0;
    if (cached < 0)
        cached = 0;
    if (stotal < 0)
        stotal = 0;
    if (sfree < 0)
        sfree = 0;

    printf("%-7s %11s %11s %11s %11s %11s %11s\n", "", "total", "used", "free", "shared",
           "buff/cache", "available");
    printf("%-7s", "Mem:");
    field(total);
    field(total - mfree - buffers - cached);
    field(mfree);
    field(0);
    field(buffers + cached);
    field(avail);
    printf("\n%-7s", "Swap:");
    field(stotal);
    field(stotal - sfree);
    field(sfree);
    putchar('\n');
    if (show_total) {
        printf("%-7s", "Total:");
        field(total + stotal);
        field(total - mfree - buffers - cached + stotal - sfree);
        field(mfree + sfree);
        putchar('\n');
    }
    return 0;
}
