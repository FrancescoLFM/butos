#ifndef FS_EXT2_H
#define FS_EXT2_H

#include <fs/vfs.h>
#include <fs/bcache.h>

/*
 * ext2, revision 0 and 1, blocks of 1, 2 or 4 KiB: the root filesystem, made by
 * scripts/mkext2.py. Files up to 2 GiB (off_t is 32 bits). A filesystem with
 * features unknown here is mounted read-only, or not at all if they change the
 * format of what there is to read (journals to replay, extents).
 *
 * Everything goes through the buffer cache of the mount, whose buffers are as
 * large as the blocks. The superblock, the group descriptors and the inodes in
 * use are kept in memory and copied to the cache when they change; the cache
 * reaches the disk at the end of every operation that changes names or
 * attributes, and when a file that was written is closed. The copies of the
 * superblock and of the descriptors in the other groups are left to e2fsck.
 *
 * A file without names that is still open is in the list of the orphans, which
 * starts in the superblock and goes on in the dtime of the inodes, as in ext3:
 * if the machine stops then, the next mount frees it.
 */

#define EXT2_MAGIC              0xEF53
#define EXT2_ROOT_INO           2
#define EXT2_FIRST_INO_REV0     11
#define EXT2_LINK_MAX           32000
#define EXT2_NDIR               12          /* pointers to blocks of the file in an inode */
#define EXT2_NBLOCKS            15          /* and to blocks of pointers, 1 to 3 levels */
#define EXT2_FAST_LINK          60          /* symbolic links shorter than this are in the inode */

#define EXT2_VALID              1           /* s_state: unmounted cleanly */
#define EXT2_ERRORS             2

#define EXT2_INCOMPAT_FILETYPE  0x0002
#define EXT2_RO_SPARSE_SUPER    0x0001
#define EXT2_RO_LARGE_FILE      0x0002
#define EXT2_INDEX_FL           0x1000      /* directory with a hash tree, inside unused entries */

struct ext2_super {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;      /* only for root */
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;           /* from here on, revision 1 */
    uint16_t s_inode_size;
    uint16_t s_block_group_nr;
    uint32_t s_feature_compat;
    uint32_t s_feature_incompat;
    uint32_t s_feature_ro_compat;
    uint8_t s_uuid[16];
    char s_volume_name[16];
    char s_last_mounted[64];
    uint32_t s_algo_bitmap;
    uint8_t s_prealloc[4];
    uint8_t s_journal_uuid[16];
    uint32_t s_journal_inum;
    uint32_t s_journal_dev;
    uint32_t s_last_orphan;
    uint8_t s_reserved[788];
};

struct ext2_group {
    uint32_t bg_block_bitmap;
    uint32_t bg_inode_bitmap;
    uint32_t bg_inode_table;
    uint16_t bg_free_blocks_count;
    uint16_t bg_free_inodes_count;
    uint16_t bg_used_dirs_count;
    uint16_t bg_flags;
    uint32_t bg_reserved[3];
};

struct ext2_inode {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks;              /* sectors, those with the pointers included */
    uint32_t i_flags;
    uint32_t i_osd1;
    uint32_t i_block[EXT2_NBLOCKS];
    uint32_t i_generation;
    uint32_t i_file_acl;
    uint32_t i_size_high;           /* of regular files */
    uint32_t i_faddr;
    uint16_t i_pad[2];
    uint16_t i_uid_high;
    uint16_t i_gid_high;
    uint32_t i_reserved;
};

struct ext2_dirent {
    uint32_t inode;                 /* 0: unused */
    uint16_t rec_len;
    uint8_t name_len;
    uint8_t type;                   /* EXT2_FT_*, with INCOMPAT_FILETYPE */
    char name[];
};

#define EXT2_DIRENT_SIZE(name_len)  ALIGN_UP(sizeof(struct ext2_dirent) + (name_len), 4)

struct ext2_node {
    uint32_t ino;
    int written;                    /* since it was opened: to be synced when it is closed */
    uint32_t last_block;            /* the last one allocated for it, the next should follow */
    struct ext2_node *orphan_next;
    struct ext2_inode raw;
};

struct ext2_fs {
    struct blk_device *dev;
    struct mount *mnt;
    struct bcache *bc;
    uint32_t bsize;
    uint32_t ptrs;                  /* pointers in a block */
    uint32_t ngroups;
    uint32_t inode_size;
    uint32_t first_ino;
    uint32_t next_generation;
    uint16_t state;                 /* s_state before the mount */
    int super_dirty;
    struct ext2_node *orphans;
    struct ext2_super sb;
    struct ext2_group *groups;
};

static inline struct ext2_fs *ext2_fs_of(struct vnode *vp)
{
    return vp->mnt->priv;
}

/* The filesystem doesn't make sense: says it and has e2fsck check it. Returns -EIO */
int ext2_corrupt(struct ext2_fs *fs, const char *what, uint32_t where);

/* alloc.c: a free block, close to goal if it can be, or -ENOSPC */
int ext2_block_alloc(struct ext2_fs *fs, uint32_t goal, uint32_t *out);
void ext2_block_free(struct ext2_fs *fs, uint32_t block);
/* A free inode for something in a directory of the given group */
int ext2_inode_alloc(struct ext2_fs *fs, uint32_t group, int dir, uint32_t *out);
void ext2_inode_free(struct ext2_fs *fs, uint32_t ino, int dir);

/* inode.c */
int ext2_node_load(struct ext2_fs *fs, uint32_t ino, struct ext2_node *n);
/* Copies the inode to the cache */
int ext2_node_flush(struct ext2_fs *fs, struct ext2_node *n);
/* Block of the disk with a block of the file, 0 in a hole; with create the hole is
   filled, by a block whose contents are still to be written (*fresh is set) */
int ext2_map(struct ext2_fs *fs, struct ext2_node *n, uint32_t index, int create, uint32_t *block, int *fresh);
/* Frees the blocks of the file from the one given on */
int ext2_shrink(struct ext2_fs *fs, struct ext2_node *n, uint32_t blocks);
ssize_t ext2_file_read(struct ext2_fs *fs, struct ext2_node *n, void *buf, size_t count, uint32_t pos);
ssize_t ext2_file_write(struct ext2_fs *fs, struct ext2_node *n, const void *buf, size_t count, uint32_t pos);
int ext2_file_truncate(struct ext2_fs *fs, struct ext2_node *n, uint32_t size);

/* dir.c: where an entry is */
struct ext2_slot {
    uint32_t block;                 /* on the disk */
    uint32_t off;
    uint32_t prev;                  /* entry before it in the block, off itself if it is the first */
    uint32_t ino;
};

int ext2_dir_find(struct ext2_fs *fs, struct ext2_node *dir, const char *name, struct ext2_slot *slot);
int ext2_dir_add(struct ext2_fs *fs, struct ext2_node *dir, const char *name, uint32_t ino, mode_t mode);
int ext2_dir_remove(struct ext2_fs *fs, struct ext2_node *dir, const struct ext2_slot *slot);
/* The name now is of another file */
int ext2_dir_replace(struct ext2_fs *fs, struct ext2_node *dir, const struct ext2_slot *slot, uint32_t ino, mode_t mode);
/* First block of a new directory, with "." and ".." */
int ext2_dir_init(struct ext2_fs *fs, struct ext2_node *dir, uint32_t parent);
/* 1, 0 or -errno */
int ext2_dir_empty(struct ext2_fs *fs, struct ext2_node *dir);
int ext2_dir_read(struct ext2_fs *fs, struct ext2_node *dir, off_t *pos, filldir_t fill, void *ctx);

#endif
