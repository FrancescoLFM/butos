/* Environment variables */

#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "../internal/libc.h"

/* environ entries allocated by setenv (freed when replaced) */
static char **owned;
static size_t nowned;
/* environ array allocated by us */
static char **env_alloc;

static size_t env_count(void)
{
    size_t n = 0;
    if (environ)
        while (environ[n])
            n++;
    return n;
}

static int is_owned(const char *s, int forget)
{
    size_t i;
    for (i = 0; i < nowned; i++)
        if (owned[i] == s) {
            if (forget)
                owned[i] = owned[--nowned];
            return 1;
        }
    return 0;
}

static int env_find(const char *name, size_t len)
{
    size_t i;

    if (!environ)
        return -1;
    for (i = 0; environ[i]; i++)
        if (!strncmp(environ[i], name, len) && environ[i][len] == '=')
            return (int) i;
    return -1;
}

char *getenv(const char *name)
{
    size_t len = strchrnul(name, '=') - name;
    int i;

    if (!len || name[len])
        return NULL;
    i = env_find(name, len);
    return i < 0 ? NULL : environ[i] + len + 1;
}

/* Ignores the environment in a set-id program */
char *secure_getenv(const char *name)
{
    return __libc_secure ? NULL : getenv(name);
}

/* Puts `entry` in environ, replacing the variable at index `i` (or appending if i < 0) */
static int env_put(char *entry, int i)
{
    if (i >= 0) {
        char *old = environ[i];
        environ[i] = entry;
        if (is_owned(old, 1))
            free(old);
        return 0;
    }
    {
        size_t n = env_count();
        char **ne;
        if (environ == env_alloc) {
            ne = realloc(env_alloc, (n + 2) * sizeof *ne);
            if (!ne)
                return -1;
        } else {
            ne = malloc((n + 2) * sizeof *ne);
            if (!ne)
                return -1;
            if (n)
                memcpy(ne, environ, n * sizeof *ne);
            free(env_alloc);
        }
        ne[n] = entry;
        ne[n + 1] = NULL;
        environ = env_alloc = ne;
    }
    return 0;
}

int setenv(const char *name, const char *value, int overwrite)
{
    size_t len, vlen;
    char *entry, **no;
    int i;

    if (!name || !(len = strlen(name)) || strchr(name, '=')) {
        errno = EINVAL;
        return -1;
    }
    i = env_find(name, len);
    if (i >= 0 && !overwrite)
        return 0;
    vlen = strlen(value);
    entry = malloc(len + vlen + 2);
    if (!entry)
        return -1;
    memcpy(entry, name, len);
    entry[len] = '=';
    memcpy(entry + len + 1, value, vlen + 1);
    no = realloc(owned, (nowned + 1) * sizeof *owned);
    if (!no) {
        free(entry);
        return -1;
    }
    owned = no;
    owned[nowned++] = entry;
    if (env_put(entry, i) < 0) {
        is_owned(entry, 1);
        free(entry);
        return -1;
    }
    return 0;
}

int unsetenv(const char *name)
{
    size_t len;
    int i;

    if (!name || !(len = strlen(name)) || strchr(name, '=')) {
        errno = EINVAL;
        return -1;
    }
    while ((i = env_find(name, len)) >= 0) {
        char *old = environ[i];
        size_t j;
        for (j = (size_t) i; environ[j]; j++)
            environ[j] = environ[j + 1];
        if (is_owned(old, 1))
            free(old);
    }
    return 0;
}

int putenv(char *s)
{
    size_t len = strchrnul(s, '=') - s;

    if (!s[len])
        return unsetenv(s);
    return env_put(s, env_find(s, len));
}

int clearenv(void)
{
    size_t i;

    for (i = 0; i < nowned; i++)
        free(owned[i]);
    nowned = 0;
    free(env_alloc);
    env_alloc = NULL;
    environ = NULL;
    return 0;
}
