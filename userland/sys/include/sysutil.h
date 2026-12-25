/*
 * Small helpers shared by the system tools (header only: every tool is a
 * single program directory built by userland/mk/prog.mk, which adds
 * -I../include through EXTRA_CFLAGS).
 */
#ifndef SYSUTIL_H
#define SYSUTIL_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SU_UNUSED __attribute__((unused))

/* Fixed-size columns: truncating long names in snprintf is intended */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif

/* Reads a whole file (procfs files have no meaningful size): malloc'd and
   NUL terminated, NULL with errno set on failure */
static SU_UNUSED char *read_file(const char *path, size_t *lenp)
{
    int fd = open(path, O_RDONLY);
    size_t len = 0, cap = 4096;
    char *buf;
    ssize_t n;

    if (fd < 0)
        return NULL;
    buf = malloc(cap);
    if (buf == NULL) {
        close(fd);
        errno = ENOMEM;
        return NULL;
    }
    while ((n = read(fd, buf + len, cap - len - 1)) != 0) {
        if (n < 0) {
            if (errno == EINTR)
                continue;
            free(buf);
            close(fd);
            return NULL;
        }
        len += (size_t) n;
        if (cap - len < 2) {
            char *nb = realloc(buf, cap * 2);

            if (nb == NULL) {
                free(buf);
                close(fd);
                errno = ENOMEM;
                return NULL;
            }
            buf = nb;
            cap *= 2;
        }
    }
    close(fd);
    buf[len] = '\0';
    if (lenp != NULL)
        *lenp = len;
    return buf;
}

/* Value of a "Key:<spaces>value" line (Linux /proc style); 0 if found */
static SU_UNUSED int proc_key(const char *text, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);

    for (const char *p = text; p != NULL && *p; ) {
        if (strncmp(p, key, kl) == 0 && p[kl] == ':') {
            const char *v = p + kl + 1;
            size_t i = 0;

            while (*v == ' ' || *v == '\t')
                v++;
            while (v[i] && v[i] != '\n' && i + 1 < n) {
                out[i] = v[i];
                i++;
            }
            out[i] = '\0';
            return 0;
        }
        p = strchr(p, '\n');
        if (p != NULL)
            p++;
    }
    return -1;
}

/* Number in kB of a /proc/meminfo-style line, -1 if missing */
static SU_UNUSED long long proc_kb(const char *text, const char *key)
{
    char val[64];

    if (text == NULL || proc_key(text, key, val, sizeof(val)) < 0)
        return -1;
    return strtoll(val, NULL, 10);
}

/* Human readable size, like coreutils -h: 1023, 1.0K, 12K, 1.5M */
static SU_UNUSED char *human_size(unsigned long long bytes, char *buf, size_t n)
{
    static const char units[] = "BKMGTPE";
    unsigned long long div = 1;
    int u = 0;

    while (bytes / div >= 1024 && u < 6) {
        div *= 1024;
        u++;
    }
    if (u == 0)
        snprintf(buf, n, "%llu", bytes);
    else if (bytes / div < 10) {
        /* one decimal, rounded up like coreutils */
        unsigned long long tenths = (bytes * 10 + div - 1) / div;

        if (tenths >= 100)
            snprintf(buf, n, "%llu%c", tenths / 10, units[u]);
        else
            snprintf(buf, n, "%llu.%llu%c", tenths / 10, tenths % 10, units[u]);
    } else {
        snprintf(buf, n, "%llu%c", (bytes + div - 1) / div, units[u]);
    }
    return buf;
}

/* Base name of argv[0] */
static SU_UNUSED const char *prog_base(const char *argv0)
{
    const char *s = strrchr(argv0, '/');

    return s ? s + 1 : argv0;
}

#endif
