/*
 * FAT32 directories: 32-byte slots holding short (8.3) entries, each one
 * optionally preceded by VFAT long name slots (13 UTF-16 characters each,
 * last part first, all carrying the checksum of the short name). Names
 * cross the system call interface as UTF-8; characters outside the Basic
 * Multilingual Plane are refused, bytes that aren't valid UTF-8 are taken
 * as Latin-1. Lookups are case-insensitive (ASCII and Latin-1), names keep
 * the case they were created with.
 */

#include <fs/fat32/fat32.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <butos/errno.h>

#define ALIAS_MAX       32767
#define DIR_SLOTS_MAX   65536

/* UTF-16 positions of the 13 characters inside a long name slot */
static const uint8_t lfn_offsets[FAT_LFN_CHARS] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };

static uint8_t lfn_checksum(const uint8_t *name)
{
    uint8_t sum = 0;

    for (int i = 0; i < 11; i++)
        sum = (uint8_t) (((sum & 1) << 7) + (sum >> 1) + name[i]);

    return sum;
}

static uint16_t fold(uint16_t c)
{
    if (c >= 'a' && c <= 'z')
        return (uint16_t) (c - 32);
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7)
        return (uint16_t) (c - 32);

    return c;
}

/* One character of UTF-8 (Latin-1 for an invalid byte), 0xFFFFFFFF outside the BMP */
static uint32_t utf8_next(const uint8_t **sp)
{
    const uint8_t *s = *sp;
    uint32_t cp;

    if (s[0] >= 0xC2 && s[0] < 0xE0 && (s[1] & 0xC0) == 0x80) {
        cp = ((uint32_t) (s[0] & 0x1F) << 6) | (s[1] & 0x3F);
        *sp = s + 2;
        return cp;
    }
    if ((s[0] & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
        cp = ((uint32_t) (s[0] & 0x0F) << 12) | ((uint32_t) (s[1] & 0x3F) << 6) | (s[2] & 0x3F);
        if (cp >= 0x800 && (cp < 0xD800 || cp > 0xDFFF)) {
            *sp = s + 3;
            return cp;
        }
    }
    if ((s[0] & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 &&
        (s[3] & 0xC0) == 0x80)
        return 0xFFFFFFFF;
    *sp = s + 1;

    return s[0];
}

int fat_name_to_utf16(const char *name, uint16_t *out)
{
    const uint8_t *s = (const uint8_t *) name;
    int len = 0;

    while (*s) {
        uint32_t cp = utf8_next(&s);

        if (cp == 0xFFFFFFFF || cp < 0x20 || (cp < 0x80 && strchr("\"*/:<>?\\|", (int) cp) != NULL))
            return -EINVAL;
        if (len >= FAT_LFN_MAX)
            return -ENAMETOOLONG;
        out[len++] = (uint16_t) cp;
    }

    return len;
}

void fat_utf16_to_name(const uint16_t *in, int len, char *out, size_t size)
{
    size_t n = 0;

    for (int i = 0; i < len; i++) {
        uint16_t c = in[i];

        if (c < 0x80) {
            if (n + 2 > size)
                break;
            out[n++] = (char) c;
        } else if (c < 0x800) {
            if (n + 3 > size)
                break;
            out[n++] = (char) (0xC0 | (c >> 6));
            out[n++] = (char) (0x80 | (c & 0x3F));
        } else {
            if (n + 4 > size)
                break;
            out[n++] = (char) (0xE0 | (c >> 12));
            out[n++] = (char) (0x80 | ((c >> 6) & 0x3F));
            out[n++] = (char) (0x80 | (c & 0x3F));
        }
    }
    out[n] = '\0';
}

/* Display form of a short name ("NAME.EXT", lower case parts as flagged) */
static int short_to_utf16(const struct fat_dirent *de, uint16_t *out)
{
    int n = 0;

    for (int i = 0; i < 8 && de->name[i] != ' '; i++) {
        uint8_t c = de->name[i];

        if (i == 0 && c == 0x05)
            c = 0xE5;
        if ((de->ntres & FAT_NT_LOWER_BASE) && c >= 'A' && c <= 'Z')
            c = (uint8_t) (c + 32);
        out[n++] = c;
    }
    if (de->name[8] != ' ') {
        out[n++] = '.';
        for (int i = 8; i < 11 && de->name[i] != ' '; i++) {
            uint8_t c = de->name[i];

            if ((de->ntres & FAT_NT_LOWER_EXT) && c >= 'A' && c <= 'Z')
                c = (uint8_t) (c + 32);
            out[n++] = c;
        }
    }

    return n;
}

static int names_equal(const uint16_t *a, int alen, const uint16_t *b, int blen)
{
    if (alen != blen)
        return 0;
    for (int i = 0; i < alen; i++)
        if (fold(a[i]) != fold(b[i]))
            return 0;

    return 1;
}

int fat_slot_read(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, struct fat_dirent *de)
{
    uint32_t lba, off;
    struct buf *b;
    int err = fat_slot_pos(fs, dir, slot, &lba, &off);

    if (err)
        return err;
    b = bread(fs->bc, lba);
    if (b == NULL)
        return -EIO;
    memcpy(de, b->data + off, FAT_SLOT_SIZE);
    brelse(b);

    return 0;
}

static int slot_write_raw(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, const void *raw)
{
    uint32_t lba, off;
    struct buf *b;
    int err = fat_slot_pos(fs, dir, slot, &lba, &off);

    if (err)
        return err;
    b = bread(fs->bc, lba);
    if (b == NULL)
        return -EIO;
    memcpy(b->data + off, raw, FAT_SLOT_SIZE);
    bdirty(fs->bc, b);
    brelse(b);

    return 0;
}

int fat_slot_write(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, const struct fat_dirent *de)
{
    return slot_write_raw(fs, dir, slot, de);
}

struct lfn_state {
    uint16_t chars[20 * FAT_LFN_CHARS];
    int next_ord;       /* part expected next (0: no sequence) */
    int total;
    uint8_t sum;
};

int fat_dir_scan(struct fat_fs *fs, struct fat_node *dir, uint32_t start, int dots,
                 fat_scan_fn fn, void *ctx)
{
    struct fat_found *e = kalloc(sizeof(*e));
    struct lfn_state *st = kcalloc(1, sizeof(*st));
    int ret = 0;

    if (e == NULL || st == NULL) {
        kfree(e);
        kfree(st);
        return -ENOMEM;
    }
    for (uint32_t slot = start; slot < DIR_SLOTS_MAX; slot++) {
        uint8_t ent[FAT_SLOT_SIZE];
        uint8_t attr;
        int err = fat_slot_read(fs, dir, slot, (struct fat_dirent *) ent);

        if (err == -ENOENT)
            break;
        if (err) {
            ret = err;
            break;
        }
        if (ent[0] == 0x00)
            break;
        if (ent[0] == FAT_DELETED) {
            st->next_ord = 0;
            continue;
        }
        attr = ent[11];
        if ((attr & 0x3F) == FAT_ATTR_LFN) {
            int ord = ent[0] & 0x1F;

            if (ent[0] & FAT_LFN_LAST) {
                if (ord == 0 || ord > 20) {
                    st->next_ord = 0;
                    continue;
                }
                st->total = ord;
                st->sum = ent[13];
            } else if (st->next_ord <= 1 || ord != st->next_ord - 1 || ent[13] != st->sum) {
                st->next_ord = 0;
                continue;
            }
            st->next_ord = ord;
            for (int i = 0; i < FAT_LFN_CHARS; i++)
                st->chars[(ord - 1) * FAT_LFN_CHARS + i] =
                    (uint16_t) (ent[lfn_offsets[i]] | (ent[lfn_offsets[i] + 1] << 8));
            continue;
        }
        if ((attr & FAT_ATTR_VOLUME) || (!dots && ent[0] == '.')) {
            st->next_ord = 0;
            continue;
        }

        memcpy(&e->de, ent, sizeof(e->de));
        e->slot = slot;
        e->nslots = 0;
        if (st->next_ord == 1 && lfn_checksum(ent) == st->sum) {
            int len = st->total * FAT_LFN_CHARS;

            for (int i = 0; i < len; i++) {
                if (st->chars[i] == 0) {
                    len = i;
                    break;
                }
            }
            if (len > 0 && len <= FAT_LFN_MAX) {
                memcpy(e->name, st->chars, (size_t) len * 2);
                e->name_len = len;
                e->nslots = (uint32_t) st->total;
            }
        }
        if (e->nslots == 0)
            e->name_len = short_to_utf16(&e->de, e->name);
        st->next_ord = 0;
        if (fn(fs, e, ctx)) {
            ret = 1;
            break;
        }
    }
    kfree(e);
    kfree(st);

    return ret;
}

struct find_ctx {
    uint16_t *query;
    int qlen;
    uint32_t cluster;
    struct fat_found *out;
};

static int find_name_fn(struct fat_fs *fs, struct fat_found *e, void *ctx)
{
    struct find_ctx *c = ctx;
    uint16_t alias[13];
    int alen;

    (void) fs;
    if (!names_equal(e->name, e->name_len, c->query, c->qlen)) {
        /* The short alias of a long name matches too */
        if (e->nslots == 0)
            return 0;
        alen = short_to_utf16(&e->de, alias);
        if (!names_equal(alias, alen, c->query, c->qlen))
            return 0;
    }
    *c->out = *e;

    return 1;
}

int fat_dir_find(struct fat_fs *fs, struct fat_node *dir, const char *name, struct fat_found *e)
{
    uint16_t *query = kalloc((FAT_LFN_MAX + 1) * sizeof(uint16_t));
    struct find_ctx ctx = { query, 0, 0, e };
    int err;

    if (query == NULL)
        return -ENOMEM;
    ctx.qlen = fat_name_to_utf16(name, query);
    if (ctx.qlen < 0) {
        kfree(query);
        return ctx.qlen == -ENAMETOOLONG ? -ENAMETOOLONG : -ENOENT;
    }
    err = fat_dir_scan(fs, dir, 0, 0, find_name_fn, &ctx);
    kfree(query);
    if (err < 0)
        return err;

    return err == 1 ? 0 : -ENOENT;
}

static int find_cluster_fn(struct fat_fs *fs, struct fat_found *e, void *ctx)
{
    struct find_ctx *c = ctx;

    (void) fs;
    if (!(e->de.attr & FAT_ATTR_DIR) || fat_entry_cluster(&e->de) != c->cluster)
        return 0;
    *c->out = *e;

    return 1;
}

int fat_dir_find_cluster(struct fat_fs *fs, struct fat_node *dir, uint32_t cluster, struct fat_found *e)
{
    struct find_ctx ctx = { NULL, 0, cluster, e };
    int err = fat_dir_scan(fs, dir, 0, 0, find_cluster_fn, &ctx);

    if (err < 0)
        return err;

    return err == 1 ? 0 : -ENOENT;
}

static int any_fn(struct fat_fs *fs, struct fat_found *e, void *ctx)
{
    (void) fs;
    (void) e;
    (void) ctx;
    return 1;
}

int fat_dir_empty(struct fat_fs *fs, struct fat_node *dir)
{
    int err = fat_dir_scan(fs, dir, 0, 0, any_fn, NULL);

    return err < 0 ? err : !err;
}

/* ---- creating entries ---- */

static int short_char_valid(uint16_t c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           (c < 0x80 && c > 0x20 && strchr("!#$%&'()-@^_`{}~", c) != NULL);
}

static uint16_t upper(uint16_t c)
{
    return c >= 'a' && c <= 'z' ? (uint16_t) (c - 32) : c;
}

/* Whether name is a plain 8.3 name in one case per part: short entry only */
static int exact_short(const uint16_t *u, int len, uint8_t *name11, uint8_t *ntres)
{
    int dot = -1, base_case = 0, ext_case = 0;

    for (int i = 0; i < len; i++) {
        if (u[i] == '.') {
            if (dot >= 0)
                return 0;
            dot = i;
        }
    }
    if (dot == 0 || len == 0 || dot == len - 1)
        return 0;
    if ((dot < 0 ? len : dot) > 8 || (dot >= 0 && len - dot - 1 > 3))
        return 0;
    memset(name11, ' ', 11);
    *ntres = 0;
    for (int i = 0, j = 0; i < len; i++) {
        uint16_t c = u[i];
        int is_ext = dot >= 0 && i > dot;
        int *cs = is_ext ? &ext_case : &base_case;

        if (i == dot) {
            j = 8;
            continue;
        }
        if (c >= 'a' && c <= 'z') {
            if (*cs == 1)
                return 0;
            *cs = 2;
        } else if (c >= 'A' && c <= 'Z') {
            if (*cs == 2)
                return 0;
            *cs = 1;
        }
        if (!short_char_valid(upper(c)))
            return 0;
        name11[j++] = (uint8_t) upper(c);
    }
    if (base_case == 2)
        *ntres |= FAT_NT_LOWER_BASE;
    if (ext_case == 2)
        *ntres |= FAT_NT_LOWER_EXT;

    return 1;
}

struct alias_ctx {
    uint8_t base[8];
    int blen;
    uint8_t ext[3];             /* blank padded */
    int plain_taken;
    uint8_t *used;              /* bitmap of the taken ~N */
};

static int ndigits(uint32_t n)
{
    int d = 1;

    while (n >= 10) {
        n /= 10;
        d++;
    }

    return d;
}

static int alias_fn(struct fat_fs *fs, struct fat_found *e, void *ctx)
{
    struct alias_ctx *a = ctx;
    const uint8_t *nm = e->de.name;
    int tilde = -1;
    uint32_t num = 0;

    (void) fs;
    if (memcmp(nm + 8, a->ext, 3) != 0)
        return 0;
    if (a->blen <= 8 && memcmp(nm, a->base, (size_t) a->blen) == 0) {
        int i;

        for (i = a->blen; i < 8 && nm[i] == ' '; i++)
            ;
        if (i == 8)
            a->plain_taken = 1;
    }
    for (int i = 0; i < 8; i++) {
        if (nm[i] == '~') {
            tilde = i;
            break;
        }
    }
    if (tilde <= 0)
        return 0;
    for (int i = tilde + 1; i < 8 && nm[i] != ' '; i++) {
        if (nm[i] < '0' || nm[i] > '9')
            return 0;
        num = num * 10 + (uint32_t) (nm[i] - '0');
        if (num > ALIAS_MAX)
            return 0;
    }
    if (num == 0 || tilde != MIN(a->blen, 7 - ndigits(num)) || memcmp(nm, a->base, (size_t) tilde) != 0)
        return 0;
    a->used[num / 8] |= (uint8_t) (1 << (num % 8));

    return 0;
}

/* Short alias for a long name, unique in dir */
static int make_alias(struct fat_fs *fs, struct fat_node *dir, const uint16_t *u, int len, uint8_t *name11)
{
    struct alias_ctx a;
    int start = 0, dot = -1, lossy = 0, err;
    uint32_t num;

    memset(&a, 0, sizeof(a));
    memset(a.ext, ' ', 3);
    while (start < len && (u[start] == '.' || u[start] == ' '))
        start++;
    for (int i = len - 1; i > start; i--) {
        if (u[i] == '.') {
            dot = i;
            break;
        }
    }
    for (int i = start; i < (dot >= 0 ? dot : len); i++) {
        uint16_t c = upper(u[i]);

        if (c == ' ' || c == '.') {
            lossy = 1;
            continue;
        }
        if (!short_char_valid(c)) {
            c = '_';
            lossy = 1;
        }
        if (a.blen == 8) {
            lossy = 1;
            break;
        }
        a.base[a.blen++] = (uint8_t) c;
    }
    if (dot >= 0) {
        int elen = 0;

        for (int i = dot + 1; i < len; i++) {
            uint16_t c = upper(u[i]);

            if (c == ' ' || c == '.') {
                lossy = 1;
                continue;
            }
            if (!short_char_valid(c)) {
                c = '_';
                lossy = 1;
            }
            if (elen == 3) {
                lossy = 1;
                break;
            }
            a.ext[elen++] = (uint8_t) c;
        }
    }
    if (a.blen == 0) {
        a.base[0] = '_';
        a.blen = 1;
        lossy = 1;
    }

    a.used = kcalloc(1, ALIAS_MAX / 8 + 1);
    if (a.used == NULL)
        return -ENOMEM;
    err = fat_dir_scan(fs, dir, 0, 1, alias_fn, &a);
    if (err < 0) {
        kfree(a.used);
        return err;
    }

    memset(name11, ' ', 11);
    memcpy(name11 + 8, a.ext, 3);
    if (!lossy && !a.plain_taken) {
        memcpy(name11, a.base, (size_t) a.blen);
        kfree(a.used);
        return 0;
    }
    for (num = 1; num <= ALIAS_MAX; num++)
        if (!(a.used[num / 8] & (1 << (num % 8))))
            break;
    kfree(a.used);
    if (num > ALIAS_MAX)
        return -ENOSPC;
    {
        int d = ndigits(num), keep = MIN(a.blen, 7 - d);
        uint32_t n = num;

        memcpy(name11, a.base, (size_t) keep);
        name11[keep] = '~';
        for (int i = keep + d; i > keep; i--) {
            name11[i] = (uint8_t) ('0' + n % 10);
            n /= 10;
        }
    }

    return 0;
}

/* First slot of a run of count free slots, growing the directory if needed */
static int find_free_run(struct fat_fs *fs, struct fat_node *dir, uint32_t count, uint32_t *out)
{
    uint32_t per_cluster = fs->cbytes / FAT_SLOT_SIZE;
    uint32_t run_start = 0, run = 0;

    for (uint32_t slot = 0; slot < DIR_SLOTS_MAX; slot++) {
        struct fat_dirent de;
        int err = fat_slot_read(fs, dir, slot, &de);

        if (err == -ENOENT) {
            /* Past the last cluster: append a zeroed one */
            err = fat_node_reserve(fs, dir, (slot / per_cluster + 1) * fs->cbytes);
            if (err)
                return err;
            err = fat_slot_read(fs, dir, slot, &de);
        }
        if (err)
            return err;
        if (de.name[0] == 0x00 || de.name[0] == FAT_DELETED) {
            if (run == 0)
                run_start = slot;
            if (++run == count) {
                *out = run_start;
                return 0;
            }
        } else {
            run = 0;
        }
    }

    return -ENOSPC;
}

int fat_dir_add(struct fat_fs *fs, struct fat_node *dir, const char *name, struct fat_dirent *de,
                uint32_t *slot, uint32_t *nslots)
{
    uint16_t *u = kalloc((FAT_LFN_MAX + FAT_LFN_CHARS) * sizeof(uint16_t));
    uint32_t count, first = 0;
    uint8_t sum;
    int len, err;

    if (u == NULL)
        return -ENOMEM;
    len = fat_name_to_utf16(name, u);
    if (len < 0) {
        kfree(u);
        return len;
    }
    if (exact_short(u, len, de->name, &de->ntres)) {
        count = 1;
    } else {
        de->ntres = 0;
        err = make_alias(fs, dir, u, len, de->name);
        if (err) {
            kfree(u);
            return err;
        }
        count = (uint32_t) (len + FAT_LFN_CHARS - 1) / FAT_LFN_CHARS + 1;
    }
    if (de->name[0] == FAT_DELETED)
        de->name[0] = 0x05;

    err = find_free_run(fs, dir, count, &first);
    if (err) {
        kfree(u);
        return err;
    }
    sum = lfn_checksum(de->name);
    /* Long name parts, the last one first */
    for (uint32_t i = 0; i + 1 < count && !err; i++) {
        uint8_t raw[FAT_SLOT_SIZE];
        uint32_t part = count - 1 - i;      /* 1-based */

        memset(raw, 0, sizeof(raw));
        raw[0] = (uint8_t) (part | (i == 0 ? FAT_LFN_LAST : 0));
        raw[11] = FAT_ATTR_LFN;
        raw[13] = sum;
        for (int k = 0; k < FAT_LFN_CHARS; k++) {
            int pos = (int) (part - 1) * FAT_LFN_CHARS + k;
            uint16_t c = pos < len ? u[pos] : pos == len ? 0x0000 : 0xFFFF;

            raw[lfn_offsets[k]] = (uint8_t) c;
            raw[lfn_offsets[k] + 1] = (uint8_t) (c >> 8);
        }
        err = slot_write_raw(fs, dir, first + i, raw);
    }
    if (!err)
        err = fat_slot_write(fs, dir, first + count - 1, de);
    kfree(u);
    if (err)
        return err;
    *slot = first + count - 1;
    *nslots = count - 1;

    return 0;
}

int fat_dir_remove(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, uint32_t nslots)
{
    for (uint32_t s = slot - nslots; s <= slot; s++) {
        struct fat_dirent de;
        int err = fat_slot_read(fs, dir, s, &de);

        if (err)
            return err;
        de.name[0] = FAT_DELETED;
        err = fat_slot_write(fs, dir, s, &de);
        if (err)
            return err;
    }

    return 0;
}
