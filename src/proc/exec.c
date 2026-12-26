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

static int elf_check(Elf32_Ehdr *eh)
{
    if (eh->e_ident[0] != 0x7F || eh->e_ident[1] != 'E' || eh->e_ident[2] != 'L' || eh->e_ident[3] != 'F')
        return -ENOEXEC;
    if (eh->e_ident[4] != ELFCLASS32 || eh->e_ident[5] != ELFDATA2LSB || eh->e_machine != EM_386 ||
        eh->e_type != ET_EXEC || eh->e_phentsize != sizeof(Elf32_Phdr) ||
        eh->e_phnum == 0 || eh->e_phnum > PHNUM_MAX)
        return -ENOEXEC;

    return 0;
}

static uint32_t elf_prot(uint32_t flags)
{
    return ((flags & PF_R) ? PROT_READ : 0) | ((flags & PF_W) ? PROT_WRITE : 0) |
           ((flags & PF_X) ? PROT_EXEC : 0);
}

/* Maps a PT_LOAD segment into mm and copies its file bytes */
static int load_segment(struct mm *mm, struct file *f, Elf32_Phdr *ph, uint8_t *chunk)
{
    uintptr_t start = ALIGN_DOWN(ph->p_vaddr, PAGE_SIZE);
    uintptr_t end = ALIGN_UP(ph->p_vaddr + ph->p_memsz, PAGE_SIZE);
    uint32_t prot = elf_prot(ph->p_flags);
    struct vma *v;
    int err;

    if (ph->p_filesz > ph->p_memsz || ph->p_vaddr < USER_START ||
        ph->p_vaddr + ph->p_memsz < ph->p_vaddr ||
        ph->p_vaddr + ph->p_memsz > USER_STACK_TOP - USER_STACK_MAX)
        return -ENOEXEC;

    /* A page shared with the previous segment */
    v = mm_find_vma(mm, start);
    if (v != NULL) {
        v->prot |= prot;
        mm_mprotect(mm, v->start, v->end - v->start, v->prot);
        start = v->end;
    }
    if (start < end) {
        err = mm_add_vma(mm, start, end, prot, VMA_IMAGE);
        if (err)
            return -ENOEXEC;
    }
    err = mm_populate(mm, ph->p_vaddr, ph->p_vaddr + ph->p_memsz);
    if (err)
        return err;

    for (uint32_t done = 0; done < ph->p_filesz; ) {
        size_t n = MIN(PAGE_SIZE, ph->p_filesz - done);
        ssize_t r = read_at(f, (off_t) (ph->p_offset + done), chunk, n);

        if (r < 0)
            return (int) r;
        if ((size_t) r != n)
            return -ENOEXEC;
        if (mm_write(mm, ph->p_vaddr + done, chunk, n))
            return -ENOMEM;
        done += n;
    }

    return 0;
}

/* System V initial stack: argc, argv, NULL, envp, NULL, auxv, strings */
static int build_stack(struct mm *mm, struct strvec *argv, struct strvec *envp,
                       uint32_t *auxv, int auxc, uintptr_t *sp_out)
{
    size_t strings = argv->len + envp->len;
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
    for (int k = 0; k < auxc * 2; k++)
        table[i++] = auxv[k];

    err = mm_write(mm, sp, table, words * 4);
    if (!err && argv->len)
        err = mm_write(mm, str_base, argv->buf, argv->len);
    if (!err && envp->len)
        err = mm_write(mm, str_base + argv->len, envp->buf, envp->len);
    kfree(table);
    *sp_out = sp;

    return err;
}

static int exec_image(struct process *p, const char *path, struct strvec *argv, struct strvec *envp, int depth)
{
    char line[SHEBANG_MAX];
    Elf32_Ehdr eh;
    Elf32_Phdr ph[PHNUM_MAX];
    struct file *f = NULL;
    struct stat st;
    struct mm *mm = NULL, *old;
    uint8_t *chunk = NULL;
    uintptr_t brk = 0, sp, phdr_addr = 0;
    uint32_t auxv[32];
    struct cred cred;
    int nodump;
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

    if ((size_t) r < sizeof(eh)) {
        err = -ENOEXEC;
        goto out;
    }
    memcpy(&eh, line, sizeof(eh));
    err = elf_check(&eh);
    if (err)
        goto out;
    r = read_at(f, (off_t) eh.e_phoff, ph, eh.e_phnum * sizeof(Elf32_Phdr));
    if (r != (ssize_t) (eh.e_phnum * sizeof(Elf32_Phdr))) {
        err = r < 0 ? (int) r : -ENOEXEC;
        goto out;
    }

    mm = mm_create();
    chunk = kalloc(PAGE_SIZE);
    if (mm == NULL || chunk == NULL) {
        err = -ENOMEM;
        goto out;
    }
    for (int i = 0; i < eh.e_phnum; i++) {
        if (ph[i].p_type == PT_PHDR)
            phdr_addr = ph[i].p_vaddr;
        if (ph[i].p_type != PT_LOAD || ph[i].p_memsz == 0)
            continue;
        if (phdr_addr == 0 && ph[i].p_offset == 0)
            phdr_addr = ph[i].p_vaddr + eh.e_phoff;
        err = load_segment(mm, f, &ph[i], chunk);
        if (err)
            goto out;
        if (ALIGN_UP(ph[i].p_vaddr + ph[i].p_memsz, PAGE_SIZE) > brk)
            brk = ALIGN_UP(ph[i].p_vaddr + ph[i].p_memsz, PAGE_SIZE);
    }
    if (brk == 0 || eh.e_entry < USER_START || eh.e_entry >= brk) {
        err = -ENOEXEC;
        goto out;
    }
    mm->brk_start = mm->brk = brk;

    err = mm_add_vma(mm, USER_STACK_TOP - USER_STACK_MAX, USER_STACK_TOP, PROT_READ | PROT_WRITE, VMA_STACK);
    if (err)
        goto out;
    if (phdr_addr) {
        auxv[auxc * 2] = AT_PHDR;       auxv[auxc++ * 2 + 1] = phdr_addr;
        auxv[auxc * 2] = AT_PHENT;      auxv[auxc++ * 2 + 1] = sizeof(Elf32_Phdr);
        auxv[auxc * 2] = AT_PHNUM;      auxv[auxc++ * 2 + 1] = eh.e_phnum;
    }
    auxv[auxc * 2] = AT_PAGESZ;         auxv[auxc++ * 2 + 1] = PAGE_SIZE;
    auxv[auxc * 2] = AT_ENTRY;          auxv[auxc++ * 2 + 1] = eh.e_entry;
    /* The new identity is needed for the stack, but p gets it only when nothing can fail
       anymore. The set-id bits of a script are ignored: only programs get here */
    cred = p->cred;
    nodump = p->nodump;
    cred_exec(p, (f->vnode->mnt->flags & MS_NOSUID) ? 0 : st.st_mode, st.st_uid, st.st_gid);
    auxv[auxc * 2] = AT_UID;            auxv[auxc++ * 2 + 1] = p->cred.uid;
    auxv[auxc * 2] = AT_EUID;           auxv[auxc++ * 2 + 1] = p->cred.euid;
    auxv[auxc * 2] = AT_GID;            auxv[auxc++ * 2 + 1] = p->cred.gid;
    auxv[auxc * 2] = AT_EGID;           auxv[auxc++ * 2 + 1] = p->cred.egid;
    auxv[auxc * 2] = AT_SECURE;         auxv[auxc++ * 2 + 1] = (uint32_t) p->nodump;
    auxv[auxc * 2] = AT_NULL;           auxv[auxc++ * 2 + 1] = 0;
    err = build_stack(mm, argv, envp, auxv, auxc, &sp);
    if (err) {
        p->cred = cred;
        p->nodump = nodump;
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
    fpu_init_state(p->fpu);
    if (p == current)
        fpu_restore(p->fpu);

    memset(p->tf, 0, sizeof(*p->tf));
    p->tf->cs = USER_CS;
    p->tf->ds = p->tf->es = p->tf->fs = p->tf->gs = p->tf->ss = USER_DS;
    p->tf->eflags = EFLAGS_IF;
    p->tf->eip = eh.e_entry;
    p->tf->useresp = sp;
    err = 0;

out:
    if (mm != NULL)
        mm_destroy(mm);
    kfree(chunk);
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
