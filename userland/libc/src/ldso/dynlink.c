/*
 * The dynamic linker, which is libc.so itself: /lib/ld-butos.so.1 is a link to it.
 *
 * For a program with a PT_INTERP the kernel also loads this library and starts it, at
 * _dlstart. It relocates itself, loads the libraries that the program needs, relocates
 * everything and jumps to the entry point of the program, whose __libc_start comes
 * back here (__dl_start_program) for the constructors. Everything is bound at once,
 * and nothing is ever unloaded: dlclose does nothing.
 *
 * Symbols are looked for in the program, then in its libraries in breadth first order,
 * then in what dlopen loaded with RTLD_GLOBAL; the libraries loaded by a dlopen also
 * look in that library and in those it needs. The functions of the libc call each
 * other directly (-Bsymbolic-functions): a program can't replace the malloc they use.
 *
 * Run by hand, or under the name "ldd", it lists the libraries of a program or starts it:
 *   /lib/ld-butos.so.1 [--list] [--library-path PATH] PROGRAM [ARGUMENT...]
 */
#ifdef SHARED

#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <link.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../internal/libc.h"
#include "../internal/ldso.h"
#include "../internal/lock.h"
#include "../internal/pthread_impl.h"
#include <butos/syscall_raw.h>

#define PAGE            4096u
#define PAGE_DOWN(a)    ((a) & ~(PAGE - 1))
#define PAGE_UP(a)      PAGE_DOWN((a) + PAGE - 1)
#define DYN_COUNT       37

typedef void (*fn_t)(void);
typedef void (*init_t)(int, char **, char **);

struct dso {
    struct dso *next;                   /* in the order they were loaded */
    struct dso *next_global;
    uintptr_t base;
    char *name;                         /* path */
    const char *soname;
    dev_t dev;
    ino_t ino;
    const Elf32_Phdr *phdr;
    int phnum;
    char *map;                          /* where it is, for dladdr */
    size_t map_len;
    uint32_t dyn[DYN_COUNT];            /* values of the DT_* below that, found: bit in has */
    uint64_t has;
    const uint32_t *gnu_hash;
    const Elf32_Dyn *dynv;
    const Elf32_Sym *syms;
    const char *strings;
    struct dso **needed;                /* DT_NEEDED, in order, NULL at the end */
    struct dso **scope;                 /* itself and all below, breadth first */
    struct dso *root;                   /* what was being loaded with it: its scope is ours too */
    char relocated, constructed, global;
    struct __tls_module tls;
    struct dso *next_fini;              /* those constructed, the last first */
};

struct lookup {
    const Elf32_Sym *sym;
    struct dso *dso;
};

static struct dso self;                 /* this library */
static struct dso *head, *tail;         /* the program and the libraries */
static struct dso *global_tail;
static struct dso *fini_list;
static const char *library_path;        /* LD_LIBRARY_PATH */
static unsigned long long loaded;
static char message[512];
static int main_argc;
static char **main_argv;

/* ---- lock ---- */

/* Recursive: constructors may call dlopen. Never skipped, because they may also start the first
   thread. A fork is done with it taken, by the only thread that the child has */
static volatile int dl_lock;
static struct __pthread *volatile dl_owner;
static int dl_depth;

void __dl_lock(void)
{
    if (dl_owner != __self()) {
        __lock(&dl_lock);
        dl_owner = __self();
    }
    dl_depth++;
}

void __dl_unlock(void)
{
    if (--dl_depth == 0) {
        dl_owner = NULL;
        __unlock(&dl_lock);
    }
}

/* ---- errors ---- */

static int fail(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(message, sizeof message, fmt, ap);
    va_end(ap);
    return -1;
}

static void die(void)
{
    dprintf(2, "%s: %s\n", main_argv && main_argv[0] ? main_argv[0] : "ld.so", message);
    _exit(127);
}

/* ---- symbols ---- */

static uint32_t gnu_hash(const char *name)
{
    uint32_t h = 5381;

    for (; *name; name++)
        h = h * 33 + (unsigned char) *name;
    return h;
}

static uint32_t sysv_hash(const char *name)
{
    uint32_t h = 0;

    for (; *name; name++) {
        h = (h << 4) + (unsigned char) *name;
        h = (h ^ ((h >> 24) & 0xF0)) & 0x0FFFFFFF;
    }
    return h;
}

/* A definition, or the address that a program gave to a function it only imports: all the
   pointers to it must be equal, but calls (plt) go straight to the function */
static int defines(const Elf32_Sym *s, int plt)
{
    int type = ELF32_ST_TYPE(s->st_info), bind = ELF32_ST_BIND(s->st_info);

    if (bind != STB_GLOBAL && bind != STB_WEAK)
        return 0;
    if (s->st_shndx == SHN_UNDEF && (plt || type == STT_TLS || !s->st_value))
        return 0;
    return s->st_value || type == STT_TLS || s->st_shndx == SHN_ABS;
}

static const Elf32_Sym *find_in(const struct dso *d, const char *name, uint32_t hash, uint32_t *old, int plt)
{
    if (d->gnu_hash) {
        const uint32_t *h = d->gnu_hash, *bloom = h + 4, *buckets = bloom + h[2], *chains = buckets + h[0];
        uint32_t word = bloom[(hash / 32) & (h[2] - 1)], i;

        if (!((word >> (hash % 32)) & (word >> ((hash >> h[3]) % 32)) & 1))
            return NULL;
        i = buckets[hash % h[0]];
        if (i == 0)
            return NULL;
        for (;; i++) {
            uint32_t c = chains[i - h[1]];

            if ((c | 1) == (hash | 1) && !strcmp(d->strings + d->syms[i].st_name, name) &&
                defines(&d->syms[i], plt))
                return &d->syms[i];
            if (c & 1)
                return NULL;
        }
    }
    if (d->has & (1ULL << DT_HASH)) {
        const uint32_t *h = (const uint32_t *) (d->base + d->dyn[DT_HASH]);

        if (!*old)
            *old = sysv_hash(name);
        for (uint32_t i = h[2 + *old % h[0]]; i; i = h[2 + h[0] + i])
            if (!strcmp(d->strings + d->syms[i].st_name, name) && defines(&d->syms[i], plt))
                return &d->syms[i];
    }
    return NULL;
}

/* In the global libraries from first on, then in a scope (may be NULL) */
static struct lookup find(struct dso *first, struct dso **scope, const char *name, const struct dso *skip, int plt)
{
    uint32_t hash = gnu_hash(name), old = 0;
    struct lookup r = { NULL, NULL };

    for (struct dso *d = first; d; d = d->next_global)
        if (d != skip && (r.sym = find_in(d, name, hash, &old, plt))) {
            r.dso = d;
            return r;
        }
    for (; scope && *scope; scope++)
        if (*scope != skip && !(*scope)->global && (r.sym = find_in(*scope, name, hash, &old, plt))) {
            r.dso = *scope;
            return r;
        }
    return r;
}

/* ---- relocation ---- */

static int relocate_table(struct dso *d, const Elf32_Rel *rel, size_t size)
{
    uint32_t last = 0;
    struct lookup def = { NULL, NULL };
    int last_plt = -1;

    for (; size >= sizeof *rel; rel++, size -= sizeof *rel) {
        uint32_t *at = (uint32_t *) (d->base + rel->r_offset), value = 0;
        uint32_t type = ELF32_R_TYPE(rel->r_info), index = ELF32_R_SYM(rel->r_info);
        const char *name = NULL;

        if (type == R_386_NONE)
            continue;
        if (type == R_386_RELATIVE) {
            /* This library did its own at the very beginning */
            if (d != &self)
                *at += d->base;
            continue;
        }
        if (index) {
            const Elf32_Sym *s = &d->syms[index];
            int plt = type == R_386_JMP_SLOT;

            name = d->strings + s->st_name;
            if (ELF32_ST_BIND(s->st_info) == STB_LOCAL) {
                def.sym = s;
                def.dso = d;
                last = 0;
            } else if (index != last || plt != last_plt) {
                def = find(head, d->root ? d->root->scope : NULL, name, type == R_386_COPY ? d : NULL, plt);
                last = type == R_386_COPY ? 0 : index;
                last_plt = plt;
            }
            if (!def.sym && ELF32_ST_BIND(s->st_info) != STB_WEAK)
                return fail("%s: undefined symbol: %s", d->name, name);
            if (def.sym)
                value = def.sym->st_value + (def.sym->st_shndx == SHN_ABS ? 0 : def.dso->base);
        } else {
            def.sym = NULL;
            def.dso = d;
            last = 0;
        }
        switch (type) {
        case R_386_32:
            *at += value;
            break;
        case R_386_PC32:
            *at += value - (uint32_t) at;
            break;
        case R_386_GLOB_DAT:
        case R_386_JMP_SLOT:
            *at = value;
            break;
        case R_386_COPY:
            if (def.sym)
                memcpy(at, (const void *) value, d->syms[index].st_size);
            break;
        case R_386_TLS_DTPMOD32:
            /* The number of the module is only for __tls_get_addr, which wants this */
            *at = def.dso ? (uint32_t) &def.dso->tls : 0;
            break;
        case R_386_TLS_DTPOFF32:
            *at += def.sym ? def.sym->st_value : 0;
            break;
        case R_386_TLS_TPOFF:
        case R_386_TLS_TPOFF32:
            if (!def.dso)
                break;
            if (!def.dso->tls.offset)
                return fail("%s: its thread local variables can only be there from the start of the program", d->name);
            value = (def.sym ? def.sym->st_value : 0) - def.dso->tls.offset;
            if (type == R_386_TLS_TPOFF)
                *at += value;
            else
                *at -= value;
            break;
        default:
            return fail("%s: unknown relocation type %u", d->name, type);
        }
    }
    return 0;
}

static int protect_text(struct dso *d, int writable)
{
    for (int i = 0; i < d->phnum; i++) {
        const Elf32_Phdr *ph = &d->phdr[i];
        uintptr_t start = PAGE_DOWN(d->base + ph->p_vaddr);
        int prot = ((ph->p_flags & PF_R) ? PROT_READ : 0) | ((ph->p_flags & PF_X) ? PROT_EXEC : 0);

        if (ph->p_type == PT_LOAD && !(ph->p_flags & PF_W) &&
            mprotect((void *) start, PAGE_UP(d->base + ph->p_vaddr + ph->p_memsz) - start,
                     prot | (writable ? PROT_WRITE : 0)) < 0)
            return fail("%s: can't change its code: %s", d->name, strerror(errno));
    }
    return 0;
}

static int relocate(struct dso *d)
{
    int text = (d->has & (1ULL << DT_TEXTREL)) || (d->dyn[DT_FLAGS] & DF_TEXTREL);

    if (d->relocated)
        return 0;
    /* Not position independent (tcc makes them) */
    if (text && protect_text(d, 1) < 0)
        return -1;
    if (relocate_table(d, (const Elf32_Rel *) (d->base + d->dyn[DT_REL]), d->dyn[DT_RELSZ]) < 0 ||
        relocate_table(d, (const Elf32_Rel *) (d->base + d->dyn[DT_JMPREL]), d->dyn[DT_PLTRELSZ]) < 0)
        return -1;
    if (text && protect_text(d, 0) < 0)
        return -1;
    for (int i = 0; i < d->phnum; i++)
        if (d->phdr[i].p_type == PT_GNU_RELRO) {
            uintptr_t start = PAGE_DOWN(d->base + d->phdr[i].p_vaddr);
            uintptr_t end = PAGE_DOWN(d->base + d->phdr[i].p_vaddr + d->phdr[i].p_memsz);

            if (end > start)
                mprotect((void *) start, end - start, PROT_READ);
        }
    d->relocated = 1;
    return 0;
}

/* ---- loading ---- */

/* Everything that comes from the program headers and from the dynamic section */
static int decode(struct dso *d)
{
    uintptr_t low = UINTPTR_MAX, high = 0;

    d->dynv = NULL;
    for (int i = 0; i < d->phnum; i++) {
        const Elf32_Phdr *ph = &d->phdr[i];

        switch (ph->p_type) {
        case PT_LOAD:
            if (ph->p_vaddr < low)
                low = PAGE_DOWN(ph->p_vaddr);
            if (ph->p_vaddr + ph->p_memsz > high)
                high = PAGE_UP(ph->p_vaddr + ph->p_memsz);
            break;
        case PT_DYNAMIC:
            d->dynv = (const Elf32_Dyn *) (d->base + ph->p_vaddr);
            break;
        case PT_TLS:
            d->tls.image = (const void *) (d->base + ph->p_vaddr);
            d->tls.len = ph->p_filesz;
            d->tls.size = ph->p_memsz;
            d->tls.align = ph->p_align;
            break;
        }
    }
    d->map = (char *) (d->base + low);
    d->map_len = high - low;
    if (!d->dynv)
        return fail("%s: not a dynamic object", d->name);
    for (const Elf32_Dyn *dyn = d->dynv; dyn->d_tag != DT_NULL; dyn++)
        if (dyn->d_tag > 0 && dyn->d_tag < DYN_COUNT) {
            d->dyn[dyn->d_tag] = dyn->d_un.d_val;
            d->has |= 1ULL << dyn->d_tag;
        } else if (dyn->d_tag == DT_GNU_HASH) {
            d->gnu_hash = (const uint32_t *) (d->base + dyn->d_un.d_ptr);
        }
    d->syms = (const Elf32_Sym *) (d->base + d->dyn[DT_SYMTAB]);
    d->strings = (const char *) (d->base + d->dyn[DT_STRTAB]);
    if (d->has & (1ULL << DT_SONAME))
        d->soname = d->strings + d->dyn[DT_SONAME];
    return 0;
}

static int segment_prot(const Elf32_Phdr *ph)
{
    return ((ph->p_flags & PF_R) ? PROT_READ : 0) | ((ph->p_flags & PF_W) ? PROT_WRITE : 0) |
           ((ph->p_flags & PF_X) ? PROT_EXEC : 0);
}

/* Maps the segments of a file. The headers are left in *eh, those of the segments in the mapping */
static int map_file(struct dso *d, int fd, Elf32_Ehdr *eh)
{
    Elf32_Phdr ph[32];
    uintptr_t low = UINTPTR_MAX, high = 0;
    char *map;

    if (read(fd, eh, sizeof *eh) != (ssize_t) sizeof *eh || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
        eh->e_ident[EI_CLASS] != ELFCLASS32 || eh->e_machine != EM_386 ||
        (eh->e_type != ET_DYN && eh->e_type != ET_EXEC) || eh->e_phentsize != sizeof ph[0] ||
        eh->e_phnum == 0 || eh->e_phnum > 32 ||
        pread(fd, ph, eh->e_phnum * sizeof ph[0], (off_t) eh->e_phoff) != (ssize_t) (eh->e_phnum * sizeof ph[0]))
        return fail("%s: not an ELF object for this machine", d->name);
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD)
            continue;
        if (ph[i].p_vaddr < low)
            low = PAGE_DOWN(ph[i].p_vaddr);
        if (ph[i].p_vaddr + ph[i].p_memsz > high)
            high = PAGE_UP(ph[i].p_vaddr + ph[i].p_memsz);
    }
    if (low >= high)
        return fail("%s: nothing to load", d->name);
    /* Room for everything, then each segment in its place */
    map = mmap(eh->e_type == ET_EXEC ? (void *) low : NULL, high - low, PROT_NONE,
               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (map == MAP_FAILED || (eh->e_type == ET_EXEC && map != (char *) low))
        return fail("%s: no room for it", d->name);
    d->base = (uintptr_t) map - low;
    for (int i = 0; i < eh->e_phnum; i++) {
        uintptr_t start = d->base + ph[i].p_vaddr, first = PAGE_DOWN(start);
        uintptr_t data = start + ph[i].p_filesz, end = start + ph[i].p_memsz;
        int prot = segment_prot(&ph[i]);

        if (ph[i].p_type != PT_LOAD || ph[i].p_memsz == 0)
            continue;
        if ((ph[i].p_vaddr ^ ph[i].p_offset) & (PAGE - 1)) {
            fail("%s: badly aligned segment", d->name);
            goto undo;
        }
        if (ph[i].p_filesz &&
            mmap((void *) first, data - first, prot, MAP_PRIVATE | MAP_FIXED, fd,
                 (off_t) PAGE_DOWN(ph[i].p_offset)) == MAP_FAILED)
            goto no_memory;
        if (end > data) {
            uintptr_t zeros = ph[i].p_filesz ? PAGE_UP(data) : first;

            if (ph[i].p_filesz && data < zeros && (prot & PROT_WRITE))
                memset((void *) data, 0, (end < zeros ? end : zeros) - data);
            if (end > zeros && mmap((void *) zeros, end - zeros, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS,
                                    -1, 0) == MAP_FAILED)
                goto no_memory;
        }
        if (ph[i].p_offset <= eh->e_phoff && eh->e_phoff + eh->e_phnum * sizeof ph[0] <= ph[i].p_offset + ph[i].p_filesz)
            d->phdr = (const Elf32_Phdr *) (start + (eh->e_phoff - ph[i].p_offset));
    }
    d->phnum = eh->e_phnum;
    if (!d->phdr) {
        fail("%s: its headers aren't loaded", d->name);
        goto undo;
    }
    return 0;

no_memory:
    fail("%s: %s", d->name, strerror(errno));
undo:
    munmap(map, high - low);
    return -1;
}

static void append(struct dso *d)
{
    d->next = NULL;
    if (tail)
        tail->next = d;
    else
        head = d;
    tail = d;
    loaded++;
}

static void make_global(struct dso *d)
{
    if (d->global)
        return;
    d->global = 1;
    d->next_global = NULL;
    if (global_tail)
        global_tail->next_global = d;
    global_tail = d;
}

/* Opens DIR/name for each directory of a list, whose "$ORIGIN" is the directory of the library
   with that path: descriptor, or -1 */
static int open_in(const char *list, const char *name, const char *origin, char *path)
{
    while (list) {
        const char *end = strchr(list, ':');
        size_t len = end ? (size_t) (end - list) : strlen(list), skip = 0, n = 0;
        int fd;

        if (!strncmp(list, "$ORIGIN", 7))
            skip = 7;
        else if (!strncmp(list, "${ORIGIN}", 9))
            skip = 9;
        if (skip && origin && strrchr(origin, '/'))
            n = (size_t) (strrchr(origin, '/') - origin);
        /* A privileged program can't trust where it is called from */
        if (len > 0 && !(skip && (!n || __libc_secure)) && n + len + strlen(name) + 2 < PATH_MAX) {
            memcpy(path, origin, n);
            sprintf(path + n, "%.*s/%s", (int) (len - skip), list + skip, name);
            fd = open(path, O_RDONLY | O_CLOEXEC);
            if (fd >= 0)
                return fd;
        }
        list = end ? end + 1 : NULL;
    }
    return -1;
}

/* All these are in this library */
static int is_self(const char *name)
{
    static const char names[][12] = { "libc.", "libm.", "libpthread.", "libdl.", "librt.", "ld-butos." };

    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (!strncmp(name, names[i], strlen(names[i])))
            return 1;
    return 0;
}

static struct dso *known(const char *name)
{
    for (struct dso *d = head; d; d = d->next)
        if (d->soname && !strcmp(d->soname, name))
            return d;
    return NULL;
}

/* The library with this name or path, loaded now if it isn't there; by is who needs it */
static struct dso *load(const char *name, const struct dso *by, int noload)
{
    char path[PATH_MAX];
    struct dso *d;
    struct stat st;
    Elf32_Ehdr eh;
    int fd = -1;

    if (strchr(name, '/')) {
        if (strlen(name) < sizeof path)
            fd = open(strcpy(path, name), O_RDONLY | O_CLOEXEC);
    } else {
        d = is_self(name) ? &self : known(name);
        if (d)
            return d;
        if (!__libc_secure)
            fd = open_in(library_path, name, NULL, path);
        for (int tag = DT_RPATH; fd < 0 && by && tag <= DT_RUNPATH; tag += DT_RUNPATH - DT_RPATH)
            if (by->has & (1ULL << tag))
                fd = open_in(by->strings + by->dyn[tag], name, by->name, path);
        if (fd < 0)
            fd = open_in("/lib:/usr/lib:/usr/local/lib", name, NULL, path);
    }
    if (fd < 0) {
        if (by)
            fail("%s: library not found, needed by %s", name, by->name);
        else
            fail("%s: %s", name, strerror(errno));
        return NULL;
    }
    if (fstat(fd, &st) < 0) {
        close(fd);
        fail("%s: %s", path, strerror(errno));
        return NULL;
    }
    for (d = head; d; d = d->next)
        if (d->ino == st.st_ino && d->dev == st.st_dev)
            break;
    if (d || noload) {
        close(fd);
        return d;
    }
    d = calloc(1, sizeof *d);
    if (!d || !(d->name = strdup(path))) {
        free(d);
        close(fd);
        fail("%s: out of memory", path);
        return NULL;
    }
    d->dev = st.st_dev;
    d->ino = st.st_ino;
    if (map_file(d, fd, &eh) < 0 || decode(d) < 0 ||
        (eh.e_type != ET_DYN && fail("%s: not a library", path) < 0)) {
        if (d->map)
            munmap(d->map, d->map_len);
        free(d->name);
        free(d);
        close(fd);
        return NULL;
    }
    close(fd);
    append(d);
    return d;
}

/* Loads what d needs, and what that needs, from the end of the list on */
static int load_needed(struct dso *d)
{
    for (; d; d = d->next) {
        size_t n = 0;

        if (d->needed)
            continue;
        for (const Elf32_Dyn *dyn = d->dynv; dyn->d_tag != DT_NULL; dyn++)
            n += dyn->d_tag == DT_NEEDED;
        d->needed = calloc(n + 1, sizeof *d->needed);
        if (!d->needed)
            return fail("out of memory");
        n = 0;
        for (const Elf32_Dyn *dyn = d->dynv; dyn->d_tag != DT_NULL; dyn++)
            if (dyn->d_tag == DT_NEEDED && !(d->needed[n++] = load(d->strings + dyn->d_un.d_val, d, 0)))
                return -1;
    }
    return 0;
}

/* d and everything below it, breadth first */
static int make_scope(struct dso *d)
{
    size_t max = 1, n = 1;

    if (d->scope)
        return 0;
    for (struct dso *o = head; o; o = o->next)
        max++;
    /* This library isn't in the list while it is only being looked for */
    d->scope = calloc(max + 1, sizeof *d->scope);
    if (!d->scope)
        return fail("out of memory");
    d->scope[0] = d;
    for (size_t i = 0; i < n; i++)
        for (struct dso **dep = d->scope[i]->needed; dep && *dep; dep++) {
            size_t j = 0;

            while (j < n && d->scope[j] != *dep)
                j++;
            if (j == n && n < max)
                d->scope[n++] = *dep;
        }
    return 0;
}

/* ---- constructors and destructors ---- */

static void construct(struct dso *d)
{
    if (d->constructed)
        return;
    d->constructed = 1;
    for (struct dso **dep = d->needed; dep && *dep; dep++)
        construct(*dep);
    d->next_fini = fini_list;
    fini_list = d;
    if (d->has & (1ULL << DT_INIT))
        ((fn_t) (d->base + d->dyn[DT_INIT]))();
    if (d->has & (1ULL << DT_INIT_ARRAY)) {
        const init_t *f = (const init_t *) (d->base + d->dyn[DT_INIT_ARRAY]);

        for (size_t n = d->dyn[DT_INIT_ARRAYSZ] / sizeof *f; n > 0; n--)
            (*f++)(main_argc, main_argv, environ);
    }
}

void __dl_start_program(void)
{
    if (head->has & (1ULL << DT_PREINIT_ARRAY)) {
        const init_t *f = (const init_t *) (head->base + head->dyn[DT_PREINIT_ARRAY]);

        for (size_t n = head->dyn[DT_PREINIT_ARRAYSZ] / sizeof *f; n > 0; n--)
            (*f++)(main_argc, main_argv, environ);
    }
    __dl_lock();
    for (struct dso *d = head->next; d; d = d->next)
        construct(d);
    construct(head);
    __dl_unlock();
}

void __dl_end_program(void)
{
    struct dso *d;

    while ((d = fini_list)) {
        fini_list = d->next_fini;
        if (d->has & (1ULL << DT_FINI_ARRAY)) {
            const fn_t *f = (const fn_t *) (d->base + d->dyn[DT_FINI_ARRAY]);

            for (size_t n = d->dyn[DT_FINI_ARRAYSZ] / sizeof *f; n > 0; n--)
                f[n - 1]();
        }
        if (d->has & (1ULL << DT_FINI))
            ((fn_t) (d->base + d->dyn[DT_FINI]))();
    }
}

/* ---- start ---- */

/* The linker defines them: the headers of this library, and its dynamic section */
extern const Elf32_Ehdr __ehdr_start __hidden;
extern const Elf32_Dyn _DYNAMIC[] __hidden;
void __hidden __dl_start_c(long *sp) __attribute__((noreturn, used));

/* As the kernel starts a program: what is on the stack goes to __dl_start_c */
__asm__(".text\n"
        ".globl _dlstart\n"
        ".type _dlstart, @function\n"
        "_dlstart:\n"
        "    xorl %ebp, %ebp\n"
        "    movl %esp, %eax\n"
        "    andl $-16, %esp\n"
        "    subl $12, %esp\n"
        "    pushl %eax\n"
        "    call __dl_start_c\n"
        "    hlt\n"
        ".size _dlstart, . - _dlstart\n");

static void usage(void)
{
    dprintf(2, "usage: %s [--list] [--library-path PATH] PROGRAM [ARGUMENT...]\n", main_argv[0]);
    _exit(2);
}

static void preload(const char *list)
{
    char name[PATH_MAX];

    while (list && *list) {
        size_t n = strcspn(list, " :");

        if (n > 0 && n < sizeof name) {
            memcpy(name, list, n);
            name[n] = '\0';
            if (!load(name, NULL, 0))
                dprintf(2, "%s: LD_PRELOAD: %s\n", main_argv[0], message);
        }
        list += n + (list[n] != '\0');
    }
}

/* After this library can use its own variables. Returns where the program starts */
static uintptr_t __attribute__((noinline)) start(long **sp_at)
{
    static struct dso program;
    long *sp = *sp_at;
    unsigned long *aux;
    uintptr_t entry = 0;
    const char *slash;
    char **p;
    int list = 0;

    main_argc = (int) sp[0];
    main_argv = (char **) (sp + 1);
    environ = main_argv + main_argc + 1;
    for (p = environ; *p; p++)
        if (!strncmp(*p, "LD_LIBRARY_PATH=", 16))
            library_path = *p + 16;
    aux = (unsigned long *) (p + 1);
    __init_tls(aux);
    for (; aux[0] != AT_NULL; aux += 2)
        switch (aux[0]) {
        case AT_PHDR:   program.phdr = (const Elf32_Phdr *) aux[1]; break;
        case AT_PHNUM:  program.phnum = (int) aux[1]; break;
        case AT_ENTRY:  entry = aux[1]; break;
        case AT_SECURE: __libc_secure = (int) aux[1]; break;
        case AT_EXECFN: program.name = (char *) aux[1]; break;
        }
    if (__libc_secure) {
        library_path = NULL;
        unsetenv("LD_LIBRARY_PATH");
        unsetenv("LD_PRELOAD");
    }
    if (program.phdr == self.phdr) {
        /* By hand */
        Elf32_Ehdr eh;
        int skip = 1, fd;

        if (main_argc < 1)
            _exit(127);
        slash = strrchr(main_argv[0], '/');
        list = !strcmp(slash ? slash + 1 : main_argv[0], "ldd");
        while (skip < main_argc && !strncmp(main_argv[skip], "--", 2)) {
            const char *opt = main_argv[skip++] + 2;

            if (!strcmp(opt, "list"))
                list = 1;
            else if (!strcmp(opt, "library-path") && skip < main_argc)
                library_path = main_argv[skip++];
            else
                usage();
        }
        if (skip >= main_argc)
            usage();
        program.name = main_argv[skip];
        program.phdr = NULL;
        fd = open(program.name, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            fail("%s: %s", program.name, strerror(errno));
            die();
        }
        if (map_file(&program, fd, &eh) < 0)
            die();
        close(fd);
        entry = program.base + eh.e_entry;
        main_argc -= skip;
        main_argv += skip;
        *sp_at = sp + skip;
        (*sp_at)[0] = main_argc;
    } else {
        for (int i = 0; i < program.phnum; i++)
            if (program.phdr[i].p_type == PT_PHDR)
                program.base = (uintptr_t) program.phdr - program.phdr[i].p_vaddr;
    }
    /* dlopen may need it, when the current directory is another */
    if (program.name && program.name[0] != '/') {
        static char path[PATH_MAX];
        size_t n;

        if (getcwd(path, sizeof path) && (n = strlen(path)) + strlen(program.name) + 2 < sizeof path) {
            path[n] = '/';
            program.name = strcpy(path + n + 1, program.name) - n - 1;
        }
    }
    if (!program.name)
        program.name = "";
    if (decode(&program) < 0) {
        if (!list)
            die();
        printf("\t%s\n", "statically linked");
        exit(0);
    }
    append(&program);
    if (!__libc_secure)
        preload(getenv("LD_PRELOAD"));
    /* A program that only needs other libraries still has this one, which they need */
    if (load_needed(head) < 0)
        die();
    if (self.next == NULL && tail != &self)
        append(&self);
    if (list) {
        for (struct dso *d = head->next; d; d = d->next)
            printf("\t%s => %s (%p)\n", d->soname ? d->soname : d->name, d->name, (void *) d->base);
        exit(0);
    }
    for (struct dso *d = head; d; d = d->next) {
        make_global(d);
        /* Those of the program are where it was linked to find them */
        __tls_add(&d->tls);
    }
    /* The program at the end: it copies variables of the libraries when they have their values */
    for (struct dso *d = head->next; d; d = d->next)
        if (relocate(d) < 0)
            die();
    if (relocate(head) < 0)
        die();
    __tls_ready();
    return entry;
}

/* Nothing that needs a relocation can be used here: no variables but those on the stack,
   no functions of other files */
void __dl_start_c(long *sp)
{
    uintptr_t base = (uintptr_t) &__ehdr_start, entry;
    uint32_t rel = 0, size = 0;

    for (const Elf32_Dyn *d = _DYNAMIC; d->d_tag != DT_NULL; d++)
        if (d->d_tag == DT_REL)
            rel = d->d_un.d_ptr;
        else if (d->d_tag == DT_RELSZ)
            size = d->d_un.d_val;
    for (const Elf32_Rel *r = (const Elf32_Rel *) (base + rel); size >= sizeof *r; r++, size -= sizeof *r)
        if (ELF32_R_TYPE(r->r_info) == R_386_RELATIVE)
            *(uint32_t *) (base + r->r_offset) += base;
    __asm__ __volatile__ ("" : : : "memory");

    /* Its own symbols for now, those that the program has in their place later. The others
       (R_386_32) add to what is there: only once, later */
    self.base = base;
    self.name = "/lib/libc.so.1";
    self.phdr = (const Elf32_Phdr *) (base + __ehdr_start.e_phoff);
    self.phnum = __ehdr_start.e_phnum;
    decode(&self);
    for (int plt = 0; plt < 2; plt++) {
        const Elf32_Rel *r = (const Elf32_Rel *) (base + self.dyn[plt ? DT_JMPREL : DT_REL]);

        for (size = self.dyn[plt ? DT_PLTRELSZ : DT_RELSZ]; size >= sizeof *r; r++, size -= sizeof *r) {
            uint32_t type = ELF32_R_TYPE(r->r_info);
            const Elf32_Sym *s = &self.syms[ELF32_R_SYM(r->r_info)];

            if ((type == R_386_GLOB_DAT || type == R_386_JMP_SLOT) && s->st_shndx != SHN_UNDEF)
                *(uint32_t *) (base + r->r_offset) = base + s->st_value;
        }
    }
    __asm__ __volatile__ ("" : : : "memory");

    entry = start(&sp);
    __asm__ __volatile__ ("movl %0, %%esp \n xorl %%edx, %%edx \n xorl %%ebp, %%ebp \n jmp *%1" : : "r"(sp), "c"(entry));
    __builtin_unreachable();
}

/* ---- <dlfcn.h> ---- */

static void set_error(void)
{
    struct __pthread *t = __self();

    free(t->dl_message);
    t->dl_message = strdup(message);
    t->dl_failed = 1;
}

char *dlerror(void)
{
    struct __pthread *t = __self();

    if (!t->dl_failed)
        return NULL;
    t->dl_failed = 0;
    return t->dl_message ? t->dl_message : "out of memory";
}

/* Takes away what a failed dlopen has added after last */
static void unload(struct dso *last)
{
    struct dso *d = last->next, *next;

    last->next = NULL;
    tail = last;
    for (; d; d = next) {
        next = d->next;
        loaded--;
        munmap(d->map, d->map_len);
        free(d->needed);
        free(d->scope);
        free(d->name);
        free(d);
    }
}

void *dlopen(const char *name, int mode)
{
    struct dso *d, *last;

    __dl_lock();
    if (!name) {
        __dl_unlock();
        return head;
    }
    last = tail;
    message[0] = '\0';
    d = load(name, NULL, (mode & RTLD_NOLOAD) != 0);
    if (!d && (mode & RTLD_NOLOAD))
        fail("%s: not loaded", name);
    if (d && last->next && load_needed(last->next) < 0)
        d = NULL;
    if (d && make_scope(d) < 0)
        d = NULL;
    for (struct dso *o = last->next; o && d; o = o->next) {
        o->root = d;
        __tls_add_late(&o->tls);
    }
    for (struct dso *o = last->next; o && d; o = o->next)
        if (relocate(o) < 0)
            d = NULL;
    if (!d) {
        set_error();
        unload(last);
    } else {
        if (mode & RTLD_GLOBAL)
            for (struct dso **o = d->scope; *o; o++)
                make_global(*o);
        construct(d);
    }
    __dl_unlock();
    return d;
}

int dlclose(void *handle)
{
    (void) handle;
    return 0;
}

static struct dso *dso_at(const void *addr)
{
    for (struct dso *d = head; d; d = d->next)
        if ((const char *) addr >= d->map && (const char *) addr < d->map + d->map_len)
            return d;
    return NULL;
}

void *dlsym(void *restrict handle, const char *restrict name)
{
    void *caller = __builtin_return_address(0), *res = NULL;
    struct lookup r = { NULL, NULL };
    struct dso *d;

    __dl_lock();
    if (handle == RTLD_DEFAULT || handle == head) {
        r = find(head, NULL, name, NULL, 0);
    } else if (handle == RTLD_NEXT) {
        d = dso_at(caller);
        r = find(d ? d->next_global : NULL, NULL, name, NULL, 0);
    } else {
        for (d = head; d && d != handle; d = d->next)
            ;
        if (d && make_scope(d) == 0) {
            uint32_t hash = gnu_hash(name), old = 0;

            for (struct dso **o = d->scope; *o && !r.sym; o++)
                if ((r.sym = find_in(*o, name, hash, &old, 0)))
                    r.dso = *o;
        } else if (!d) {
            fail("dlsym: not a library");
            set_error();
            __dl_unlock();
            return NULL;
        }
    }
    if (!r.sym) {
        fail("undefined symbol: %s", name);
        set_error();
    } else if (ELF32_ST_TYPE(r.sym->st_info) == STT_TLS) {
        struct __tls_index at = { &r.dso->tls, r.sym->st_value };

        res = __tls_get_addr(&at);
    } else {
        res = (void *) (r.sym->st_value + (r.sym->st_shndx == SHN_ABS ? 0 : r.dso->base));
    }
    __dl_unlock();
    return res;
}

/* Number of symbols: only the old hash table says it, in the new one it is after the last chain */
static uint32_t symbol_count(const struct dso *d)
{
    const uint32_t *h = d->gnu_hash;
    uint32_t last = 0;

    if (d->has & (1ULL << DT_HASH))
        return ((const uint32_t *) (d->base + d->dyn[DT_HASH]))[1];
    if (!h)
        return 0;
    for (uint32_t i = 0; i < h[0]; i++)
        if (h[4 + h[2] + i] > last)
            last = h[4 + h[2] + i];
    if (last < h[1])
        return h[1];
    while (!(h[4 + h[2] + h[0] + last - h[1]] & 1))
        last++;
    return last + 1;
}

int dladdr(const void *addr, Dl_info *info)
{
    uintptr_t best = 0;
    struct dso *d;

    __dl_lock();
    d = dso_at(addr);
    if (d) {
        uint32_t n = symbol_count(d);

        info->dli_fname = d->name;
        info->dli_fbase = d->map;
        info->dli_sname = NULL;
        info->dli_saddr = NULL;
        for (uint32_t i = 1; i < n; i++) {
            const Elf32_Sym *s = &d->syms[i];
            uintptr_t at = d->base + s->st_value;

            if (s->st_shndx == SHN_UNDEF || ELF32_ST_TYPE(s->st_info) == STT_TLS || !defines(s, 0) ||
                at > (uintptr_t) addr || at <= best || (s->st_size && (uintptr_t) addr >= at + s->st_size))
                continue;
            best = at;
            info->dli_sname = d->strings + s->st_name;
            info->dli_saddr = (void *) at;
        }
    }
    __dl_unlock();
    return d != NULL;
}

int dl_iterate_phdr(int (*fn)(struct dl_phdr_info *, size_t, void *), void *data)
{
    int r = 0;

    for (struct dso *d = head; d && !r; d = d->next) {
        struct dl_phdr_info info = { 0 };

        info.dlpi_addr = d->base;
        info.dlpi_name = d == head ? "" : d->name;
        info.dlpi_phdr = d->phdr;
        info.dlpi_phnum = (Elf32_Half) d->phnum;
        info.dlpi_adds = loaded;
        info.dlpi_tls_modid = d->tls.id;
        r = fn(&info, sizeof info, data);
    }
    return r;
}

#endif
