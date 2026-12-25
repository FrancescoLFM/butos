#include <fs/fat.h>
#include <mm/kheap.h>
#include <libs/string.h>
#include <libs/print.h>

file_t *file_open(fat_fs_t *fs, entry_t *entry)
{
    file_t *file;

    file = kalloc(sizeof(*file));
    if (file == NULL) {
        puts("Malloc error: not enough space to allocate file");
        return NULL;
    }

    file->path = NULL;
    file->entry = kalloc(sizeof(*file->entry));
    if (file->entry == NULL) {
        kfree(file);
        puts("Malloc error: not enough space to allocate file entry");
        return NULL;
    }
    memcpy(file->entry, entry, sizeof(*file->entry));
    file->cache = cache_init((entry->size / fs->volume->cluster_sizeb) + 1, fs->volume->cluster_sizeb, 
                              read_cluster, write_cluster);
    if (file->cache == NULL) {
        puts("File error: not enough space to init the file cache");
        kfree(file->entry);
        kfree(file);
        return NULL;
    }
    file->cluster = WORDS_TO_LONG(entry->high_cluster, entry->low_cluster);

    return file;
}

uint8_t file_readb(file_t *file, fat_fs_t *fs, uint32_t offset)
{
    uint32_t cluster;

    if (offset >= file->entry->size)
        return FAT_EOF;

    cluster = cluster_chain_read(fs, file->cluster, offset / fs->volume->cluster_sizeb);
    return cache_readb(file->cache, fs, cluster, offset % fs->volume->cluster_sizeb);
}

uint8_t *file_read(file_t *file, fat_fs_t *fs, uint32_t offset, size_t size)
{
    uint8_t *buffer;

    buffer = kalloc(size * sizeof(*buffer));
    if (buffer == NULL) {
        puts("Memory error: not enough space to save file buffer");
        return NULL;
    }

    for (size_t i=0; i < size; i++)
        buffer[i] = file_readb(file, fs, offset + i);

    return buffer;
}

uint8_t file_writeb(file_t *file, fat_fs_t *fs, uint32_t offset, uint8_t data)
{
    uint32_t cluster;
    uint32_t cluster_chain_len;
    uint32_t needed_clusters;
    uint32_t new_cluster;
    uint32_t last_cluster;

    /* Grow the cluster chain from its tail until it covers offset */
    needed_clusters = offset / fs->volume->cluster_sizeb + 1;
    cluster_chain_len = cluster_chain_get_len(fs, file->cluster);
    if (needed_clusters > cluster_chain_len) {
        last_cluster = cluster_chain_read(fs, file->cluster, cluster_chain_len - 1);
        for (; cluster_chain_len < needed_clusters; cluster_chain_len++) {
            new_cluster = fat_table_alloc_cluster(fs, EOC1);
            if (new_cluster == CLUSTER_ALLOC_ERR)
                return EXIT_FAILURE;
            fat_table_write(fs, last_cluster, new_cluster);
            last_cluster = new_cluster;
        }
    }

    if (offset >= file->entry->size)
        file->entry->size = offset + 1;

    cluster = cluster_chain_read(fs, file->cluster, offset / fs->volume->cluster_sizeb);
    cache_writeb(file->cache, fs, cluster, offset % fs->volume->cluster_sizeb, data);

    return EXIT_SUCCESS;
}

/* Returns the number of bytes written, less than size if the disk is full */
size_t file_write(file_t *file, fat_fs_t *fs, uint32_t offset, uint8_t *data, size_t size)
{
    size_t i;

    for (i=0; i < size; i++)
        if (file_writeb(file, fs, offset + i, data[i]))
            break;

    return i;
}

/* Writes the file data, its directory entry (size) and the FAT back to the disk */
uint8_t file_sync(fat_fs_t *fs, file_t *file)
{
    dir_t *dir;

    cache_flush(file->cache, fs);
    if (file->path == NULL)
        return EXIT_FAILURE;

    dir = dir_open_path(fs, file->path);
    if (dir == NULL)
        return EXIT_FAILURE;
    dir_entry_override(fs, dir, file->entry->short_name, file->entry);
    dir_close(fs, dir);
    fat_fs_sync(fs);

    return EXIT_SUCCESS;
}

file_t *file_open_path(fat_fs_t *fs, char *path)
{
    entry_t *entry;
    dir_t *starting_dir;
    char *save_path = path;
    file_t *ret;

    /* root check */
    if (*path == '/') {
        starting_dir = fs->root_dir;
        ++path;
    }
    else
        return NULL;

    dir_scan(fs, starting_dir);
    entry = dir_search_path(fs, starting_dir, path);
    if (entry == NULL) 
        return NULL;
    if (entry->attr != FILE_ATTR) {
        kfree(entry);
        return NULL;
    }

    ret = file_open(fs, entry);
    kfree(entry);
    if (ret == NULL)
        return NULL;
    ret->path = strdup(save_path);
    if (ret->path != NULL)
        rstrip_path(ret->path);

    return ret;
}

int ctoupper(char c)
{
    if (c >= 'a' && c <= 'z')
        return c - ('a' - 'A');
    else
        return c;
}

void entry_name_copy(entry_t *entry, char *filename)
{
    int j;

    for (int i = 0; i < SHORT_NAME_LEN; i++)
        entry->short_name[i] = ' ';

    for (j = 0; j < FILENAME_LEN && filename[j]; j++) {
        if (filename[j] == '.') {
            j++;
            break;
        }
        entry->short_name[j] = ctoupper(filename[j]);
    }

    for (int k = 0; k < FILE_EXT_LEN && filename[j]; k++, j++)
        entry->short_name[FILENAME_LEN + k] = ctoupper(filename[j]);

    return;
}

entry_t *file_entry_create(char *filename, uint32_t cluster)
{
    entry_t *entry;

    entry = kcalloc(1, sizeof(*entry));
    if (entry == NULL)
        return NULL;

    entry_name_copy(entry, filename);

    entry->low_cluster = cluster & 0xFFFF;
    entry->high_cluster = cluster >> 16;
    entry->attr = FILE_ATTR;

    return entry;
}

void rstrip_path(char *path)
{
    size_t len;
    size_t i;
    len = strlen(path);

    for (i=len; i; i--)
        if (path[i] == '/') {
            path[i] = '\0';
            return;
        }

    /* File in the root directory */
    if (path[0] == '/')
        path[1] = '\0';

    return;
}

uint8_t file_create(fat_fs_t *fs, char *path, char *filename)
{
    uint32_t cluster;
    dir_t *dir;
    entry_t *file_entry;
    uint8_t status;

    dir = dir_open_path(fs, path);
    if (dir == NULL)
        return EXIT_FAILURE;
    dir_scan(fs, dir);
    if ((file_entry = dir_search(dir, filename)) != NULL) {
        kfree(file_entry);
        dir_close(fs, dir);
        return EXIT_FAILURE;
    }
    cluster = fat_table_alloc_cluster(fs, EOC1);
    if (cluster == CLUSTER_ALLOC_ERR) {
        dir_close(fs, dir);
        return EXIT_FAILURE;
    }
    file_entry = file_entry_create(filename, cluster);
    if (file_entry == NULL) {
        fat_table_write(fs, cluster, 0);
        fs->info.free_cluster_count++;
        dir_close(fs, dir);
        return EXIT_FAILURE;
    }
    
    status = dir_entry_create(fs, dir, file_entry);
    if (status) {
        fat_table_write(fs, cluster, 0);
        fs->info.free_cluster_count++;
    }

    dir_close(fs, dir);
    kfree(file_entry);
    fat_fs_sync(fs);

    return status;
}

uint8_t file_delete(fat_fs_t *fs, char *path)
{
    dir_t *dir;
    file_t *file;
    entry_t *dummy_entry;

    file = file_open_path(fs, path);
    if (file == NULL)
        return EXIT_FAILURE;
    if (file->path == NULL) {
        file_close(fs, file);
        return EXIT_FAILURE;
    }
    dir = dir_open_path(fs, file->path);
    if (dir == NULL) {
        file_close(fs, file);
        return EXIT_FAILURE;
    }
    dummy_entry = kcalloc(1, sizeof(*dummy_entry));
    if (dummy_entry == NULL) {
        dir_close(fs, dir);
        file_close(fs, file);
        return EXIT_FAILURE;
    }
    /* Deleted entries are marked by their first byte */
    dummy_entry->short_name[0] = INVALID_ENTRY;
    dir_scan(fs, dir);
    dir_entry_override(fs, dir, file->entry->short_name, dummy_entry);

    cluster_chain_free(fs, file->cluster);

    file_close(fs, file);
    dir_close(fs, dir);
    kfree(dummy_entry);
    fat_fs_sync(fs);
    
    return EXIT_SUCCESS;
}

void file_close(fat_fs_t *fs, file_t *file) 
{
    if (file->path != NULL)
        kfree(file->path);
    /* BUTOS FAILS HERE FOR SOME REASON */
    cache_flush(file->cache, fs);
    cache_fini(file->cache);
    kfree(file->entry);
    kfree(file);
}
#define FAT_MASK        0x0FFFFFFF
#define IS_EOC(c)       (((c) & FAT_MASK) >= 0x0FFFFFF8 || ((c) & FAT_MASK) < 2)

size_t file_read_buf(file_t *file, fat_fs_t *fs, uint32_t offset, uint8_t *buf, size_t size)
{
    uint32_t csz = fs->volume->cluster_sizeb;
    uint32_t cluster;
    size_t done = 0;

    if (offset >= file->entry->size)
        return 0;
    if (size > file->entry->size - offset)
        size = file->entry->size - offset;

    cluster = cluster_chain_read(fs, file->cluster, offset / csz);
    while (done < size) {
        uint32_t in = (offset + done) % csz;
        size_t n = MIN(size - done, csz - in);
        uint8_t *block;

        if (IS_EOC(cluster))
            break;
        block = cache_block(file->cache, fs, cluster, 0);
        if (block == NULL)
            break;
        memcpy(buf + done, block + in, n);
        done += n;
        if (done < size)
            cluster = fat_table_read(fs, cluster) & FAT_MASK;
    }

    return done;
}

/* Makes the cluster chain of file long enough for size bytes, returns 0 or 1 if the disk is full */
static uint8_t file_chain_grow(file_t *file, fat_fs_t *fs, uint32_t size)
{
    uint32_t csz = fs->volume->cluster_sizeb;
    uint32_t needed = size ? (size + csz - 1) / csz : 1;
    uint32_t len = cluster_chain_get_len(fs, file->cluster);
    uint32_t last, next;

    if (needed <= len)
        return EXIT_SUCCESS;
    last = cluster_chain_read(fs, file->cluster, len - 1);
    for (; len < needed; len++) {
        next = fat_table_alloc_cluster(fs, EOC2);
        if (next == CLUSTER_ALLOC_ERR)
            return EXIT_FAILURE;
        fat_table_write(fs, last, next);
        last = next;
    }

    return EXIT_SUCCESS;
}

/* Copies size bytes (zeros if buf is NULL) at offset, the chain must already cover them */
static size_t file_put_buf(file_t *file, fat_fs_t *fs, uint32_t offset, const uint8_t *buf, size_t size)
{
    uint32_t csz = fs->volume->cluster_sizeb;
    uint32_t cluster = cluster_chain_read(fs, file->cluster, offset / csz);
    size_t done = 0;

    while (done < size) {
        uint32_t in = (offset + done) % csz;
        size_t n = MIN(size - done, csz - in);
        uint8_t *block;

        if (IS_EOC(cluster))
            break;
        block = cache_block(file->cache, fs, cluster, 1);
        if (block == NULL)
            break;
        if (buf != NULL)
            memcpy(block + in, buf + done, n);
        else
            memset(block + in, 0, n);
        done += n;
        if (done < size)
            cluster = fat_table_read(fs, cluster) & FAT_MASK;
    }
    if (offset + done > file->entry->size)
        file->entry->size = offset + done;

    return done;
}

size_t file_write_buf(file_t *file, fat_fs_t *fs, uint32_t offset, const uint8_t *buf, size_t size)
{
    uint32_t old_size = file->entry->size;

    if (size == 0)
        return 0;
    if (file_chain_grow(file, fs, offset + size)) {
        /* Disk full: write what fits in the clusters already allocated */
        uint32_t csz = fs->volume->cluster_sizeb;
        uint32_t room = cluster_chain_get_len(fs, file->cluster) * csz;

        if (offset >= room)
            return 0;
        size = room - offset;
    }
    if (offset > old_size && file_put_buf(file, fs, old_size, NULL, offset - old_size) != offset - old_size)
        return 0;

    return file_put_buf(file, fs, offset, buf, size);
}

uint8_t file_truncate(file_t *file, fat_fs_t *fs, uint32_t size)
{
    uint32_t csz = fs->volume->cluster_sizeb;
    uint32_t keep, last, next;

    if (size > file->entry->size) {
        uint32_t gap = size - file->entry->size;

        if (file_chain_grow(file, fs, size))
            return EXIT_FAILURE;
        return file_put_buf(file, fs, file->entry->size, NULL, gap) == gap ? EXIT_SUCCESS : EXIT_FAILURE;
    }

    keep = size ? (size + csz - 1) / csz : 1;
    /* Dirty lines of the clusters given back must not be written over a new owner */
    cache_invalidate(file->cache, fs);
    last = cluster_chain_read(fs, file->cluster, keep - 1);
    next = fat_table_read(fs, last) & FAT_MASK;
    if (!IS_EOC(next)) {
        fat_table_write(fs, last, EOC2);
        cluster_chain_free(fs, next);
    }
    file->entry->size = size;

    return EXIT_SUCCESS;
}
