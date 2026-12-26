#ifndef FS_FAT32_FAT32_H
#define FS_FAT32_FAT32_H

/*
 * FAT32 filesystem (internal header of src/fs/fat32/).
 *
 * table.c  FAT access, cluster allocation, cluster <-> sector
 * dir.c    directory slots: scanning with long file names (VFAT), short
 *          alias generation, adding/removing entries
 * fat32.c  mount, vnode ops
 *
 * FAT has no owners nor permission bits. Entries written here have them in
 * the place of the creation time, which POSIX doesn't have: ctime_tenth, 0 to
 * 199 in a real one, is FAT_META with the high bits, ctime and cdate are the
 * rest of
 *     mode (12 bits) | uid (12 bits) << 12 | gid (12 bits) << 24
 * so they follow the file when it's renamed, and other systems just see an odd
 * creation date. Ids go up to 4094, 4095 stands for 65534 (nobody). Entries
 * without the mark belong to root: 0755, or 0555 if read-only. The root
 * directory has no entry and is always 0755. scripts/fat_perms.py writes the
 * same format into the image.
 *
 * Every sector goes through the mount's buffer cache (fs/bcache.c).
 * Inode numbers: a directory is its first cluster, a file is
 * FAT_FILE_INO | the position of its short entry on the disk (sector * 16 +
 * index), which changes when the file is renamed.
 */

#include <fs/vfs.h>
#include <fs/bcache.h>

#define FAT_ATTR_RO         0x01
#define FAT_ATTR_HIDDEN     0x02
#define FAT_ATTR_SYSTEM     0x04
#define FAT_ATTR_VOLUME     0x08
#define FAT_ATTR_DIR        0x10
#define FAT_ATTR_ARCHIVE    0x20
#define FAT_ATTR_LFN        0x0F

/* ntres: lower case base name / extension of a short-only entry (NT, Linux) */
#define FAT_NT_LOWER_BASE   0x08
#define FAT_NT_LOWER_EXT    0x10

#define FAT_META            0xE0
#define FAT_META_MASK       0xF0
#define FAT_ID_MAX          4094
#define FAT_ID_NOBODY       4095
#define ID_NOBODY           65534

#define FAT_DELETED         0xE5
#define FAT_LFN_LAST        0x40
#define FAT_LFN_CHARS       13
#define FAT_LFN_MAX         255

#define FAT_MASK            0x0FFFFFFF
#define FAT_EOC             0x0FFFFFFF
#define FAT_BAD             0x0FFFFFF7
#define FAT_IS_EOC(v)       (((v) & FAT_MASK) >= 0x0FFFFFF8)

#define FAT_FILE_INO        0x80000000u
#define FAT_SLOT_SIZE       32

struct fat_dirent {
    uint8_t name[11];
    uint8_t attr;
    uint8_t ntres;
    uint8_t ctime_tenth;
    uint16_t ctime;
    uint16_t cdate;
    uint16_t adate;
    uint16_t cluster_hi;
    uint16_t mtime;
    uint16_t mdate;
    uint16_t cluster_lo;
    uint32_t size;
} __packed;

struct fat_fs {
    struct blk_device *dev;
    struct bcache *bc;
    struct mount *mnt;
    uint32_t spc;               /* sectors per cluster */
    uint32_t cbytes;            /* bytes per cluster */
    uint32_t fat_start;         /* first sector of the first FAT */
    uint32_t fat_size;          /* sectors per FAT */
    uint32_t nfats;
    uint32_t data_start;        /* sector of cluster 2 */
    uint32_t nclusters;         /* data clusters: valid ones are 2 .. nclusters + 1 */
    uint32_t root_cluster;
    uint32_t fsinfo_sector;
    uint32_t free_count;
    uint32_t next_free;
};

/* In-memory state of a file or directory (vnode->priv) */
struct fat_node {
    uint32_t first;             /* first cluster, 0 for an empty file */
    uint32_t size;
    uint8_t attr;
    uint8_t ntres;
    uint8_t ctime_tenth;        /* the creation time or, with the mark, mode and owner */
    uint16_t ctime, cdate, adate, mtime, mdate;
    /* Where the short entry is (not for the root, nor after unlink) */
    int has_loc;
    uint32_t dir_first;         /* first cluster of the parent directory */
    uint32_t slot;              /* slot index of the short entry in it */
    uint32_t nslots;            /* long name slots right before it */
    uint32_t ent_lba, ent_off;  /* sector and offset of the short entry */
    /* Chain cache: hint_idx-th cluster of the chain is hint_clu; last cluster and length */
    uint32_t hint_idx, hint_clu;
    uint32_t chain_len, chain_last;
    int written;                /* modified since the last sync */
};

/* Directory entry found by a scan */
struct fat_found {
    struct fat_dirent de;
    uint32_t slot;              /* short entry */
    uint32_t nslots;            /* valid long name slots before it */
    uint16_t name[FAT_LFN_MAX + 1];
    int name_len;               /* UTF-16 units of the name (long one if any, else the short one) */
};

/* table.c */
uint32_t fat_cluster_lba(struct fat_fs *fs, uint32_t cluster);
int fat_valid_cluster(struct fat_fs *fs, uint32_t cluster);
/* FAT entry of a cluster (masked), or FAT_BAD on I/O error */
uint32_t fat_get(struct fat_fs *fs, uint32_t cluster);
int fat_set(struct fat_fs *fs, uint32_t cluster, uint32_t value);
/* New end-of-chain cluster linked after prev (0: none), zeroed if zero: 0 or -ENOSPC/-EIO */
int fat_alloc(struct fat_fs *fs, uint32_t prev, int zero, uint32_t *out);
void fat_free_chain(struct fat_fs *fs, uint32_t first);
/* Counts the free clusters by scanning the FAT */
uint32_t fat_count_free(struct fat_fs *fs);
/* index-th cluster of the chain of node (using and updating its hint), 0 past the end */
uint32_t fat_node_cluster(struct fat_fs *fs, struct fat_node *n, uint32_t index);
/* Makes the chain of n cover at least bytes (allocating zeroed clusters): 0, -ENOSPC, -EIO */
int fat_node_reserve(struct fat_fs *fs, struct fat_node *n, uint32_t bytes);
/* Frees the clusters past the first keep ones */
int fat_node_shrink(struct fat_fs *fs, struct fat_node *n, uint32_t keep);
void fat_node_forget_chain(struct fat_node *n);
/* Sector and byte offset of a slot of a directory, -ENOENT past its end */
int fat_slot_pos(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, uint32_t *lba, uint32_t *off);

/* dir.c */
typedef int (*fat_scan_fn)(struct fat_fs *fs, struct fat_found *e, void *ctx);
/* Visits every entry of dir from slot start (deleted ones, volume labels and "." / ".."
   excluded unless dots): 1 when fn stopped the scan, 0 at the end, -errno */
int fat_dir_scan(struct fat_fs *fs, struct fat_node *dir, uint32_t start, int dots,
                 fat_scan_fn fn, void *ctx);
/* Name (UTF-8) to UTF-16: length, -ENAMETOOLONG or -EINVAL for invalid characters */
int fat_name_to_utf16(const char *name, uint16_t *out);
/* UTF-16 to UTF-8 (size bytes at most with the NUL) */
void fat_utf16_to_name(const uint16_t *in, int len, char *out, size_t size);
/* Finds name in dir: 0 (*e filled), -ENOENT */
int fat_dir_find(struct fat_fs *fs, struct fat_node *dir, const char *name, struct fat_found *e);
/* Finds the entry of a directory by its first cluster */
int fat_dir_find_cluster(struct fat_fs *fs, struct fat_node *dir, uint32_t cluster, struct fat_found *e);
/* Adds name with the short entry template de (name fields are filled here): slot of the short entry */
int fat_dir_add(struct fat_fs *fs, struct fat_node *dir, const char *name, struct fat_dirent *de,
                uint32_t *slot, uint32_t *nslots);
/* Marks the slots of an entry deleted */
int fat_dir_remove(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, uint32_t nslots);
/* Reads / writes the short entry at a slot */
int fat_slot_read(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, struct fat_dirent *de);
int fat_slot_write(struct fat_fs *fs, struct fat_node *dir, uint32_t slot, const struct fat_dirent *de);
/* Whether a directory has nothing but "." and "..": 1, 0 or -errno */
int fat_dir_empty(struct fat_fs *fs, struct fat_node *dir);

/* fat32.c */
/* Node standing for a directory whose first cluster is known (for slot access) */
void fat_dir_node_init(struct fat_node *n, uint32_t first);
uint32_t fat_entry_cluster(const struct fat_dirent *de);

#endif
