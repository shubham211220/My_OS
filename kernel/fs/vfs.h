#ifndef VFS_H
#define VFS_H
#include "../kernel.h"

/* ── File/node type flags ───────────────────────────────────── */
#define VFS_FILE        0x01    /* Regular file          */
#define VFS_DIRECTORY   0x02    /* Directory             */
#define VFS_CHARDEV     0x04    /* Character device      */
#define VFS_BLOCKDEV    0x08    /* Block device          */
#define VFS_SYMLINK     0x10    /* Symbolic link         */

/* ── Open flags ─────────────────────────────────────────────── */
#define O_READ          0x01
#define O_WRITE         0x02
#define O_CREATE        0x04
#define O_APPEND        0x08

/* Forward declaration */
typedef struct vfs_node vfs_node_t;

/* ── VFS operations table (virtual function table) ──────────── */
typedef struct {
    /* Read 'size' bytes from 'offset' in 'node' into 'buffer' */
    int32_t  (*read)   (vfs_node_t* node, uint32_t offset, uint32_t size, void* buffer);
    /* Write 'size' bytes from 'buffer' to 'offset' in 'node' */
    int32_t  (*write)  (vfs_node_t* node, uint32_t offset, uint32_t size, const void* buffer);
    /* Open the node with given flags. Return false on error. */
    bool     (*open)   (vfs_node_t* node, uint32_t flags);
    /* Close the node */
    void     (*close)  (vfs_node_t* node);
    /* Return the Nth child of a directory node, or NULL if no more */
    vfs_node_t* (*readdir)(vfs_node_t* node, uint32_t index);
} vfs_ops_t;

/* ── VFS Node (inode-like structure) ────────────────────────── */
typedef struct vfs_node {
    char         name[256];     /* File or directory name          */
    uint32_t     flags;         /* Type: VFS_FILE, VFS_DIRECTORY   */
    uint32_t     size;          /* File size in bytes              */
    uint32_t     inode;         /* Unique ID within its filesystem */
    vfs_ops_t*   ops;           /* Pointer to operations table     */
    void*        fs_data;       /* Filesystem-specific private data*/
} vfs_node_t;

/* ── Stat structure ──────────────────────────────────────────── */
typedef struct {
    char     name[256];
    uint32_t size;
    uint32_t flags;
    uint32_t inode;
} vfs_stat_t;

/* ── VFS API ─────────────────────────────────────────────────── */
void        vfs_init(void);
bool        vfs_mount(const char* path, vfs_node_t* root);
int         vfs_open(const char* path, uint32_t flags);
void        vfs_close(int fd);
int32_t     vfs_read(int fd, void* buffer, uint32_t size);
int32_t     vfs_write(int fd, const void* buffer, uint32_t size);
vfs_node_t* vfs_readdir(const char* path, uint32_t index);
bool        vfs_stat(const char* path, vfs_stat_t* stat);
bool        vfs_seek(int fd, uint32_t offset);

#endif
