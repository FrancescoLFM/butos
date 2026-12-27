#include <proc/exec.h>
#include <proc/elf.h>
#include <proc/signal.h>
#include <arch/cpu.h>
#include <arch/uaccess.h>
#include <fs/vfs.h>
#include <mm/kheap.h>
#include <mm/vmm.h>
#include <mm/pmm.h>
#include <libs/string.h>
#include <butos/errno.h>
#include <butos/mman.h>
#include <butos/mount.h>

#define INTERP_DEPTH_MAX    4
#define SHEBANG_MAX         128
#define PHNUM_MAX           32

/* Where programs that can go anywhere (ET_DYN) are loaded. Those without an interpreter are
   dynamic linkers run by hand, which will load a program there: they go with the libraries,
   and the heap starts where it leaves room for the program */
#define PIE_BASE            0x08000000u
#define HAND_BRK            0x10000000u

/* NUL-separated strings */
struct strvec {
    char *buf;
    size_t len;
    size_t cap;
    int count;
};

static void sv_free(struct strvec *sv)
{
    kfree(sv->buf);
    memset(sv, 0, sizeof(*sv));
}

static int sv_push(struct strvec *sv, const char *s, size_t n)
{
    if (sv->count >= EXEC_ARGC_MAX || sv->len + n + 1 > EXEC_ARG_MAX)
        return -E2BIG;
    if (sv->len + n + 1 > sv->cap) {
        size_t cap = sv->cap ? sv->cap : 256;
        char *buf;

        while (cap < sv->len + n + 1)
            cap *= 2;
        buf = krealloc(sv->buf, cap);
        if (buf == NULL)
            return -ENOMEM;
        sv->buf = buf;
        sv->cap = cap;
    }
    memcpy(sv->buf + sv->len, s, n);
    sv->buf[sv->len + n] = '\0';
    sv->len += n + 1;
    sv->count++;

    return 0;
}

static int sv_from_array(struct strvec *sv, char *const arr[])
{
    for (int i = 0; arr != NULL && arr[i] != NULL; i++) {
        int err = sv_push(sv, arr[i], strlen(arr[i]));
        if (err)
            return err;
    }

    return 0;
}

/* Pointer to the string after s */
static const char *sv_next(const char *s)
{
    return s + strlen(s) + 1;
}

static ssize_t read_at(struct file *f, off_t off, void *buf, size_t n)
{
    size_t done = 0;

    while (done < n) {
        off_t pos = off + (off_t) done;
        ssize_t r = f->ops->read(f, (uint8_t *) buf + done, n - done, &pos);

        if (r < 0)
            return r;
        if (r == 0)
            break;
        done += (size_t) r;
    }

    return (ssize_t) done;
}

/* Rewrites argv for "#!interp [arg]": interp [arg] path argv[1..] */
static int shebang_argv(const char *line, const char *path, struct strvec *argv)
{
    struct strvec out = { 0 };
    const char *p = line + 2, *interp, *arg = NULL;
    size_t interp_len, arg_len = 0;
    const char *s;
    int err;

    while (*p == ' ' || *p == '\t')
        p++;
    interp = p;
    while (*p && *p != ' ' && *p != '\t')
        p++;
    interp_len = (size_t) (p - interp);
    while (*p == ' ' || *p == '\t')
        p++;
    if (*p) {
        arg = p;
        arg_len = strlen(p);
        while (arg_len && (arg[arg_len - 1] == ' ' || arg[arg_len - 1] == '\t'))
            arg_len--;
    }
    if (interp_len == 0)
        return -ENOEXEC;

    err = sv_push(&out, interp, interp_len);
    if (!err && arg_len)
        err = sv_push(&out, arg, arg_len);
    if (!err)
        err = sv_push(&out, path, strlen(path));
    s = argv->buf;
    for (int i = 0; !err && i < argv->count; i++, s = sv_next(s))
        if (i > 0)
            err = sv_push(&out, s, strlen(s));
    if (err) {
        sv_free(&out);
        return err;
    }
    sv_free(argv);
    *argv = out;

    return 0;
}

/* An ELF file to load, the program or its interpreter */
struct image {
    struct file *f;
    uintptr_t bias;         /* added to the addresses of the file */
    uintptr_t end;          /* of the segments, page aligned */
    uintptr_t phdr;         /* program headers in memory, 0 if they aren't there */
    Elf32_Ehdr eh;
    Elf32_Phdr ph[PHNUM_MAX];
};

static int elf_check(const Elf32_Ehdr *eh)
{
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' || eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F')
        return -ENOEXEC;
    if (eh->e_ident[4] != ELFCLASS32 || eh->e_ident[5] != ELFDATA2LSB || eh->e_machine != EM_386 ||
        (eh->e_type != ET_EXEC && eh->e_type != ET_DYN) || eh->e_phentsize != sizeof(Elf32_Phdr) ||
        eh->e_phnum == 0 || eh->e_phnum > PHNUM_MAX)
        return -ENOEXEC;

    return 0;
}

static int read_headers(struct image *img)
{
    size_t size;
    ssize_t r = read_at(img->f, 0, &img->eh, sizeof(img->eh));
    int err;

    if (r != (ssize_t) sizeof(img->eh))
        return r < 0 ? (int) r : -ENOEXEC;
    err = elf_check(&img->eh);
    if (err)
        return err;
    size = img->eh.e_phnum * sizeof(Elf32_Phdr);
    r = read_at(img->f, (off_t) img->eh.e_phoff, img->ph, size);

    return r == (ssize_t) size ? 0 : r < 0 ? (int) r : -ENOEXEC;
}

static uint32_t elf_prot(uint32_t flags)
{
    return ((flags & PF_R) ? PROT_READ : 0) | ((flags & PF_W) ? PROT_WRITE : 0) |
           ((flags & PF_X) ? PROT_EXEC : 0);
}

/* Copies the bytes of a segment, when its pages can't be those of the file */
static int copy_segment(struct mm *mm, struct file *f, const Elf32_Phdr *ph, uintptr_t vaddr)
{
    uintptr_t start = ALIGN_DOWN(vaddr, PAGE_SIZE), end = ALIGN_UP(vaddr + ph->p_memsz, PAGE_SIZE);
    uint32_t prot = elf_prot(ph->p_flags);
    struct vma *v = mm_find_vma(mm, start);
    uint8_t *chunk;
    int err = 0;

    /* A page shared with the previous segment */
    if (v != NULL) {
        prot |= v->prot;
        mm_mprotect(mm, v->start, v->end - v->start, prot);
        start = v->end;
    }
    if (start < end && mm_add_vma(mm, start, end, prot, VMA_IMAGE))
        return -ENOEXEC;
    chunk = kalloc(PAGE_SIZE);
    if (chunk == NULL)
        return -ENOMEM;
    for (uint32_t done = 0; done < ph->p_filesz && !err; ) {
        size_t n = MIN(PAGE_SIZE, ph->p_filesz - done);
        ssize_t r = read_at(f, (off_t) (ph->p_offset + done), chunk, n);

        if (r != (ssize_t) n)
            err = r < 0 ? (int) r : -ENOEXEC;
        else if (mm_write(mm, vaddr + done, chunk, n))
            err = -ENOMEM;
        done += n;
    }
    kfree(chunk);

    return err;
}

/* Zeros from the end of the file bytes to that of their page */
static int zero_tail(struct mm *mm, uintptr_t from, uintptr_t to)
{
    static const uint8_t zeros[256];
    int err = 0;

    for (; from < to && !err; from += MIN(sizeof(zeros), to - from))
        err = mm_write(mm, from, zeros, MIN(sizeof(zeros), to - from));

    return err ? -ENOMEM : 0;
}

/* Maps a PT_LOAD segment into mm: the pages of the file, read when they are needed and shared
   with whoever runs it too, then zeros */
static int load_segment(struct mm *mm, struct image *img, const Elf32_Phdr *ph)
{
    uintptr_t vaddr = ph->p_vaddr + img->bias;
    uintptr_t start = ALIGN_DOWN(vaddr, PAGE_SIZE), end = ALIGN_UP(vaddr + ph->p_memsz, PAGE_SIZE);
    uintptr_t data_end = vaddr + ph->p_filesz, file_end = ALIGN_UP(data_end, PAGE_SIZE);
    struct vnode *vp = img->f->vnode;
    int err = 0;

    if (ph->p_filesz > ph->p_memsz || vaddr < USER_START || vaddr + ph->p_memsz < vaddr ||
        vaddr + ph->p_memsz > USER_STACK_TOP - USER_STACK_MAX || ph->p_offset + ph->p_filesz < ph->p_offset)
        return -ENOEXEC;

    if (ph->p_filesz == 0) {
        file_end = start;
    } else if ((vaddr ^ ph->p_offset) & (PAGE_SIZE - 1) || mm_find_vma(mm, start) != NULL || vp == NULL ||
               (vp->ops->getpage == NULL && !vp->ops->cache_pages)) {
        return copy_segment(mm, img->f, ph, vaddr);
    } else {
        struct stat st;

        err = vfs_getattr(vp, &st);
        if (!err && (uint32_t) st.st_size < ph->p_offset + ph->p_filesz)
            err = -ENOEXEC;
        if (!err)
            err = mm_map_image(mm, start, file_end, elf_prot(ph->p_flags), vp, ph->p_offset / PAGE_SIZE);
        if (!err && ph->p_memsz > ph->p_filesz)
            err = zero_tail(mm, data_end, MIN(file_end, vaddr + ph->p_memsz));
    }
    if (!err && file_end < end && mm_add_vma(mm, file_end, end, elf_prot(ph->p_flags), VMA_IMAGE))
        err = -ENOEXEC;

    return err;
}

/* Loads every segment. The bias is there already */
static int load_image(struct mm *mm, struct image *img)
{
    for (int i = 0; i < img->eh.e_phnum; i++) {
        const Elf32_Phdr *ph = &img->ph[i];
        uintptr_t end = ALIGN_UP(ph->p_vaddr + img->bias + ph->p_memsz, PAGE_SIZE);
        int err;

        if (ph->p_type == PT_PHDR)
            img->phdr = ph->p_vaddr + img->bias;
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0)
            continue;
        if (img->phdr == 0 && ph->p_offset == 0)
            img->phdr = ph->p_vaddr + img->bias + img->eh.e_phoff;
        err = load_segment(mm, img, ph);
        if (err)
            return err;
        if (end > img->end)
            img->end = end;
    }
    img->eh.e_entry += img->bias;
    if (img->end == 0 || img->eh.e_entry < USER_START || img->eh.e_entry >= img->end)
        return -ENOEXEC;

    return 0;
}

/* Address for an image that can go anywhere, below the other mappings: 0 if there is no room */
static uintptr_t free_bias(struct mm *mm, const struct image *img)
{
    uintptr_t end = 0;

    for (int i = 0; i < img->eh.e_phnum; i++)
        if (img->ph[i].p_type == PT_LOAD && img->ph[i].p_vaddr + img->ph[i].p_memsz > end)
            end = img->ph[i].p_vaddr + img->ph[i].p_memsz;

    return end ? mm_find_gap(mm, ALIGN_UP(end, PAGE_SIZE)) : 0;
}

/* Loads the dynamic linker that the program asks for: *out is NULL if it doesn't */
static int load_interp(struct mm *mm, const struct image *prog, struct image **out)
{
    const Elf32_Phdr *ph = NULL;
    struct image *img;
    char *path;
    int err;

    *out = NULL;
    for (int i = 0; i < prog->eh.e_phnum && ph == NULL; i++)
        if (prog->ph[i].p_type == PT_INTERP)
            ph = &prog->ph[i];
    if (ph == NULL)
        return 0;
    if (ph->p_filesz < 2 || ph->p_filesz > PATH_MAX)
        return -ENOEXEC;
    path = kalloc(PATH_MAX);
    img = kcalloc(1, sizeof(*img));
    *out = img;
    if (path == NULL || img == NULL) {
        kfree(path);
        return -ENOMEM;
    }
    if (read_at(prog->f, (off_t) ph->p_offset, path, ph->p_filesz) != (ssize_t) ph->p_filesz ||
        path[ph->p_filesz - 1] != '\0')
        err = -ENOEXEC;
    else
        err = vfs_open_exec(path, &img->f);
    kfree(path);
    if (!err)
        err = read_headers(img);
    if (!err && img->eh.e_type == ET_DYN) {
        img->bias = free_bias(mm, img);
        if (img->bias == 0)
            err = -ENOMEM;
    }

    return err ? err : load_image(mm, img);
}

static void image_free(struct image *img)
{
    if (img != NULL && img->f != NULL)
        file_put(img->f);
    kfree(img);
}

static int has_interp(const struct image *img)
{
    for (int i = 0; i < img->eh.e_phnum; i++)
        if (img->ph[i].p_type == PT_INTERP)
            return 1;

    return 0;
}

/* System V initial stack: argc, argv, NULL, envp, NULL, auxv, strings */
static int build_stack(struct mm *mm, const char *path, struct strvec *argv, struct strvec *envp,
                       uint32_t *auxv, int auxc, uintptr_t *sp_out)
{
    size_t strings = argv->len + envp->len + strlen(path) + 1;
    size_t words = 1 + (size_t) argv->count + 1 + (size_t) envp->count + 1 + (size_t) auxc * 2;
    uintptr_t str_base = ALIGN_DOWN(USER_STACK_TOP - 16 - strings, 16);
    uintptr_t sp = ALIGN_DOWN(str_base - words * 4, 16);
    uint32_t *table = kalloc(words * 4);
    uintptr_t addr;
    const char *s;
    size_t i = 0;
    int err;

    if (table == NULL)
        return -ENOMEM;
    table[i++] = (uint32_t) argv->count;
    addr = str_base;
    for (int k = 0; k < argv->count; k++) {
        table[i++] = addr;
        addr += strlen(argv->buf + (addr - str_base)) + 1;
    }
    table[i++] = 0;
    s = envp->buf;
    for (int k = 0; k < envp->count; k++, s = sv_next(s)) {
        table[i++] = addr;
        addr += strlen(s) + 1;
    }
    table[i++] = 0;
    for (int k = 0; k < auxc; k++) {
        table[i++] = auxv[k * 2];
        table[i++] = auxv[k * 2] == AT_EXECFN ? addr : auxv[k * 2 + 1];
    }

    err = mm_write(mm, sp, table, words * 4);
    if (!err && argv->len)
        err = mm_write(mm, str_base, argv->buf, argv->len);
    if (!err && envp->len)
        err = mm_write(mm, str_base + argv->len, envp->buf, envp->len);
    if (!err)
        err = mm_write(mm, addr, path, strlen(path) + 1);
    kfree(table);
    *sp_out = sp;

    return err;
}

static int exec_image(struct process *p, const char *path, struct strvec *argv, struct strvec *envp, int depth)
{
    char line[SHEBANG_MAX];
    struct image *img = NULL, *interp = NULL;
    struct file *f = NULL;
    struct stat st;
    struct mm *mm = NULL, *old;
    uintptr_t sp;
    uint32_t auxv[32];
    struct cred cred;
    int nodump, alone = 1;
    struct thread *t = p == current ? current_thread : p->threads;
    int auxc = 0;
    ssize_t r;
    int err;

    err = vfs_open_exec(path, &f);
    if (err)
        return err;
    err = f->ops->stat(f, &st);
    if (err)
        goto out;

    r = read_at(f, 0, line, sizeof(line) - 1);
    if (r < 0) {
        err = (int) r;
        goto out;
    }
    line[r] = '\0';
    if (r >= 2 && line[0] == '#' && line[1] == '!') {
        char *nl = strchr(line, '\n');

        if (depth >= INTERP_DEPTH_MAX) {
            err = -ELOOP;
            goto out;
        }
        if (nl == NULL && r == sizeof(line) - 1) {
            err = -ENOEXEC;
            goto out;
        }
        if (nl != NULL)
            *nl = '\0';
        if (nl != NULL && nl > line && nl[-1] == '\r')
            nl[-1] = '\0';
        file_put(f);
        f = NULL;
        err = shebang_argv(line, path, argv);
        if (err)
            return err;
        /* The interpreter is the first word of the new argv */
        return exec_image(p, argv->buf, argv, envp, depth + 1);
    }

    mm = mm_create();
    img = kcalloc(1, sizeof(*img));
    if (mm == NULL || img == NULL) {
        err = -ENOMEM;
        goto out;
    }
    img->f = f;
    f = NULL;
    err = read_headers(img);
    if (err)
        goto out;
    if (img->eh.e_type == ET_DYN) {
        img->bias = has_interp(img) ? PIE_BASE : free_bias(mm, img);
        if (img->bias == 0) {
            err = -ENOEXEC;
            goto out;
        }
    }
    err = load_image(mm, img);
    if (err)
        goto out;
    mm->brk_start = mm->brk = img->eh.e_type == ET_DYN && img->bias != PIE_BASE ? HAND_BRK : img->end;
    err = load_interp(mm, img, &interp);
    if (err)
        goto out;

    err = mm_add_vma(mm, USER_STACK_TOP - USER_STACK_MAX, USER_STACK_TOP, PROT_READ | PROT_WRITE, VMA_STACK);
    if (err)
        goto out;
    if (img->phdr) {
        auxv[auxc * 2] = AT_PHDR;       auxv[auxc++ * 2 + 1] = img->phdr;
        auxv[auxc * 2] = AT_PHENT;      auxv[auxc++ * 2 + 1] = sizeof(Elf32_Phdr);
        auxv[auxc * 2] = AT_PHNUM;      auxv[auxc++ * 2 + 1] = img->eh.e_phnum;
    }
    auxv[auxc * 2] = AT_PAGESZ;         auxv[auxc++ * 2 + 1] = PAGE_SIZE;
    auxv[auxc * 2] = AT_ENTRY;          auxv[auxc++ * 2 + 1] = img->eh.e_entry;
    if (interp != NULL) {
        auxv[auxc * 2] = AT_BASE;       auxv[auxc++ * 2 + 1] = interp->bias;
    }
    /* From here on the process has only this thread: if it can't start the program, it ends too */
    if (p == current) {
        alone = p->nthreads == 1;
        err = proc_single_thread();
        if (err)
            goto out;
    }
    /* The new identity is needed for the stack, but p gets it only when nothing can fail
       anymore. The set-id bits of a script are ignored: only programs get here */
    cred = p->cred;
    nodump = p->nodump;
    cred_exec(p, (img->f->vnode->mnt->flags & MS_NOSUID) ? 0 : st.st_mode, st.st_uid, st.st_gid);
    auxv[auxc * 2] = AT_UID;            auxv[auxc++ * 2 + 1] = p->cred.uid;
    auxv[auxc * 2] = AT_EUID;           auxv[auxc++ * 2 + 1] = p->cred.euid;
    auxv[auxc * 2] = AT_GID;            auxv[auxc++ * 2 + 1] = p->cred.gid;
    auxv[auxc * 2] = AT_EGID;           auxv[auxc++ * 2 + 1] = p->cred.egid;
    auxv[auxc * 2] = AT_SECURE;         auxv[auxc++ * 2 + 1] = (uint32_t) p->nodump;
    auxv[auxc * 2] = AT_EXECFN;         auxv[auxc++ * 2 + 1] = 0;   /* build_stack knows it */
    auxv[auxc * 2] = AT_NULL;           auxv[auxc++ * 2 + 1] = 0;
    err = build_stack(mm, path, argv, envp, auxv, auxc, &sp);
    if (err) {
        p->cred = cred;
        p->nodump = nodump;
        if (!alone)
            proc_exit(SIGKILL);
        goto out;
    }

    /* Point of no return: switch to the new image */
    old = p->mm;
    p->mm = mm;
    if (p == current)
        mm_activate(mm);
    if (old != NULL)
        mm_destroy(old);
    mm = NULL;

    fd_close_on_exec(p);
    signal_exec_reset(p);
    {
        char **list = kalloc(sizeof(char *) * (size_t) (argv->count + 1));
        const char *s = argv->buf;

        if (list != NULL) {
            for (int i = 0; i < argv->count; i++, s = sv_next(s))
                list[i] = (char *) s;
            proc_set_cmdline(p, argv->count, list);
            kfree(list);
        }
    }
    fpu_init_state(t->fpu);
    if (p == current)
        fpu_restore(t->fpu);

    memset(t->tf, 0, sizeof(*t->tf));
    t->tf->cs = USER_CS;
    t->tf->ds = t->tf->es = t->tf->fs = t->tf->gs = t->tf->ss = USER_DS;
    t->tf->eflags = EFLAGS_IF;
    t->tf->eip = interp != NULL ? interp->eh.e_entry : img->eh.e_entry;
    t->tf->useresp = sp;
    t->tls_base = 0;
    t->clear_tid = NULL;
    err = 0;

out:
    if (mm != NULL)
        mm_destroy(mm);
    image_free(img);
    image_free(interp);
    if (f != NULL)
        file_put(f);

    return err;
}

int exec_kernel(struct process *p, const char *path, char *const argv[], char *const envp[])
{
    struct strvec args = { 0 }, env = { 0 };
    int err;

    err = sv_from_array(&args, argv);
    if (!err)
        err = sv_from_array(&env, envp);
    if (!err)
        err = exec_image(p, path, &args, &env, 0);
    sv_free(&args);
    sv_free(&env);

    return err;
}

static int copy_strvec(struct strvec *sv, char *const *uarr)
{
    char *buf;
    int err = 0;

    if (uarr == NULL)
        return 0;
    buf = kalloc(PAGE_SIZE);
    if (buf == NULL)
        return -ENOMEM;
    for (int i = 0; ; i++) {
        char *uptr;
        long len;

        if (copy_from_user(&uptr, &uarr[i], sizeof(uptr))) {
            err = -EFAULT;
            break;
        }
        if (uptr == NULL)
            break;
        len = strncpy_from_user(buf, uptr, PAGE_SIZE);
        if (len < 0) {
            err = len == -ENAMETOOLONG ? -E2BIG : (int) len;
            break;
        }
        err = sv_push(sv, buf, (size_t) len);
        if (err)
            break;
    }
    kfree(buf);

    return err;
}

long exec_user(const char *upath, char *const *uargv, char *const *uenvp)
{
    struct strvec args = { 0 }, env = { 0 };
    char *path = kalloc(PATH_MAX);
    long err;

    if (path == NULL)
        return -ENOMEM;
    err = strncpy_from_user(path, upath, PATH_MAX);
    if (err >= 0)
        err = copy_strvec(&args, uargv);
    if (err >= 0)
        err = copy_strvec(&env, uenvp);
    /* Programs take argv[0] for granted, and privileged ones have been fooled this way */
    if (err >= 0 && args.count == 0)
        err = sv_push(&args, "", 0);
    if (err >= 0)
        err = exec_image(current, path, &args, &env, 0);
    sv_free(&args);
    sv_free(&env);
    kfree(path);

    return err;
}
