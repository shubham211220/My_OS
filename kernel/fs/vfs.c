/*
 * MyOS — Virtual File System (VFS) Layer
 * File: kernel/fs/vfs.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHY A VFS?
 *
 * Real OSes support MULTIPLE filesystems:
 *   Linux:   ext4, FAT32, btrfs, tmpfs, procfs, devfs...
 *   Windows: NTFS, FAT32, exFAT, ReFS...
 *
 * Without VFS, every application would need to know WHICH
 * filesystem it's talking to. That's impossible.
 *
 * The VFS is an ABSTRACTION LAYER. It provides one unified
 * interface for all filesystems:
 *
 *   Application code:
 *     vfs_open("/files/hello.txt", O_READ)
 *     vfs_read(fd, buffer, 100)
 *     vfs_close(fd)
 *
 *   VFS routes to the right driver:
 *     "/files/" → mounted FAT32 partition → fat32_read()
 *     "/dev/kbd" → keyboard device driver → kbd_read()
 *     "/proc/ps" → in-memory procfs → proc_read()
 *
 * ═══════════════════════════════════════════════════════════
 * KEY VFS CONCEPTS:
 *
 * MOUNT POINT:
 *   A directory in the tree where a filesystem is "attached".
 *   Example: mount FAT32 partition at "/"
 *   Example: mount tmpfs (RAM disk) at "/tmp"
 *
 * FILE DESCRIPTOR (FD):
 *   An integer that represents an open file.
 *   vfs_open() returns an FD. vfs_read/write/close take an FD.
 *   This is exactly how Linux/POSIX works!
 *
 * INODE:
 *   Internal structure representing a file/directory.
 *   Contains: size, creation time, permissions, data location.
 *   NOT the filename — filenames are stored in directory entries.
 *
 * VFS NODE (vnode):
 *   Our simplified version combining inode + operations.
 *   Each vnode has a pointer to an "operations table" (vtable)
 *   with function pointers: read, write, open, close, readdir.
 *
 * ═══════════════════════════════════════════════════════════
 * OUR VFS STRUCTURE:
 *
 *   vfs_node_t
 *   ├── name[256]      (file/directory name)
 *   ├── flags          (file type: regular, directory, device...)
 *   ├── size           (file size in bytes)
 *   ├── inode          (unique ID within its filesystem)
 *   ├── ops            (pointer to vfs_ops_t — the vtable)
 *   └── fs_data        (pointer to filesystem-specific data)
 *
 *   vfs_ops_t  (function pointer table)
 *   ├── read(node, offset, size, buffer)
 *   ├── write(node, offset, size, buffer)
 *   ├── open(node, flags)
 *   ├── close(node)
 *   └── readdir(node, index) → returns child node
 *
 *   MOUNT TABLE:
 *   ├── "/" → FAT32 filesystem root node
 *   └── (more mounts later)
 *
 *   FILE DESCRIPTOR TABLE (per-process eventually):
 *   ├── fd=0 → stdin  (keyboard)
 *   ├── fd=1 → stdout (VGA terminal)
 *   ├── fd=2 → stderr (VGA terminal)
 *   └── fd=3+ → open files
 */

#include "vfs.h"
#include "../kernel.h"
#include "../memory/heap.h"

/* ── Mount table ────────────────────────────────────────────── */
#define MAX_MOUNTS  8

typedef struct {
    char         path[256];     /* Mount point path (e.g., "/")  */
    vfs_node_t*  root;          /* Root node of this filesystem  */
    bool         in_use;
} mount_entry_t;

static mount_entry_t mount_table[MAX_MOUNTS];

/* ── File descriptor table ──────────────────────────────────── */
#define MAX_FD  64

typedef struct {
    vfs_node_t* node;       /* The file this FD refers to   */
    uint32_t    offset;     /* Current read/write position  */
    uint32_t    flags;      /* Open flags (O_READ, O_WRITE) */
    bool        in_use;
} fd_entry_t;

static fd_entry_t fd_table[MAX_FD];

/* ── vfs_init: Initialize VFS ───────────────────────────────── */
void vfs_init(void) {
    for (int i = 0; i < MAX_MOUNTS; i++) mount_table[i].in_use = false;
    for (int i = 0; i < MAX_FD;     i++) fd_table[i].in_use    = false;

    vga_puts_color("  [VFS] ", VGA_CYAN);
    vga_puts("Virtual File System initialized\n");
}

/* ── vfs_mount: Mount a filesystem at a path ────────────────── */
bool vfs_mount(const char* path, vfs_node_t* root) {
    for (int i = 0; i < MAX_MOUNTS; i++) {
        if (!mount_table[i].in_use) {
            /* Copy path */
            int j = 0;
            while (path[j] && j < 255) { mount_table[i].path[j] = path[j]; j++; }
            mount_table[i].path[j] = '\0';
            mount_table[i].root    = root;
            mount_table[i].in_use  = true;

            vga_puts_color("  [VFS] ", VGA_CYAN);
            vga_puts("Mounted '");
            vga_puts(root->name);
            vga_puts("' at '");
            vga_puts(path);
            vga_puts("'\n");
            return true;
        }
    }
    return false;   /* Mount table full */
}

/* ── path_starts_with: check if path starts with prefix ─────── */
static bool path_starts_with(const char* path, const char* prefix) {
    while (*prefix) {
        if (*path++ != *prefix++) return false;
    }
    return true;
}

/* ── str_len helper ─────────────────────────────────────────── */
static int vfs_strlen(const char* s) {
    int n = 0; while (s[n]) n++; return n;
}

/* ── vfs_resolve: Find the node for a given path ────────────── */
/*
 * Traverses the filesystem tree to find the node at 'path'.
 * Example: "/files/hello.txt"
 *   1. Find mount at "/" → FAT32 root node
 *   2. Look up "files" in root directory → directory node
 *   3. Look up "hello.txt" in "files" → file node
 *   4. Return that file node
 */
static vfs_node_t* vfs_resolve(const char* path) {
    /* Find the best matching mount point */
    mount_entry_t* best = NULL;
    int best_len = -1;

    for (int i = 0; i < MAX_MOUNTS; i++) {
        if (!mount_table[i].in_use) continue;
        int len = vfs_strlen(mount_table[i].path);
        if (path_starts_with(path, mount_table[i].path) && len > best_len) {
            best     = &mount_table[i];
            best_len = len;
        }
    }

    if (!best) return NULL;

    /* Walk the path from the mount point root */
    vfs_node_t* node = best->root;
    const char* p    = path + best_len;

    /* Skip leading slash */
    while (*p == '/') p++;

    while (*p && node) {
        /* Extract next path component */
        char component[256];
        int ci = 0;
        while (*p && *p != '/' && ci < 255) component[ci++] = *p++;
        component[ci] = '\0';
        while (*p == '/') p++;     /* Skip slashes */

        if (ci == 0) break;        /* Trailing slash — we're at directory */

        /* Look up component in current directory */
        if (!node->ops || !node->ops->readdir) return NULL;

        vfs_node_t* child = NULL;
        for (uint32_t idx = 0; ; idx++) {
            child = node->ops->readdir(node, idx);
            if (!child) break;     /* No more entries */

            /* Compare names */
            bool match = true;
            for (int k = 0; k <= ci; k++) {
                if (child->name[k] != component[k]) { match = false; break; }
            }
            if (match) break;
            child = NULL;
        }
        node = child;
    }
    return node;
}

/* ── vfs_open: Open a file and return a file descriptor ──────── */
int vfs_open(const char* path, uint32_t flags) {
    vfs_node_t* node = vfs_resolve(path);
    if (!node) return -1;   /* File not found */

    /* Call the node's open hook if it has one */
    if (node->ops && node->ops->open) {
        if (!node->ops->open(node, flags)) return -1;
    }

    /* Find a free file descriptor slot */
    for (int fd = 3; fd < MAX_FD; fd++) {   /* 0,1,2 reserved for stdin/out/err */
        if (!fd_table[fd].in_use) {
            fd_table[fd].node   = node;
            fd_table[fd].offset = 0;
            fd_table[fd].flags  = flags;
            fd_table[fd].in_use = true;
            return fd;
        }
    }
    return -1;   /* Too many open files */
}

/* ── vfs_close: Close a file descriptor ────────────────────── */
void vfs_close(int fd) {
    if (fd < 0 || fd >= MAX_FD || !fd_table[fd].in_use) return;

    vfs_node_t* node = fd_table[fd].node;
    if (node->ops && node->ops->close) {
        node->ops->close(node);
    }
    fd_table[fd].in_use = false;
}

/* ── vfs_read: Read from an open file ───────────────────────── */
int32_t vfs_read(int fd, void* buffer, uint32_t size) {
    if (fd < 0 || fd >= MAX_FD || !fd_table[fd].in_use) return -1;

    fd_entry_t* entry = &fd_table[fd];
    if (!entry->node->ops || !entry->node->ops->read) return -1;

    int32_t bytes = entry->node->ops->read(entry->node, entry->offset, size, buffer);
    if (bytes > 0) entry->offset += (uint32_t)bytes;
    return bytes;
}

/* ── vfs_write: Write to an open file ───────────────────────── */
int32_t vfs_write(int fd, const void* buffer, uint32_t size) {
    if (fd < 0 || fd >= MAX_FD || !fd_table[fd].in_use) return -1;

    fd_entry_t* entry = &fd_table[fd];
    if (!entry->node->ops || !entry->node->ops->write) return -1;

    int32_t bytes = entry->node->ops->write(entry->node, entry->offset, size, buffer);
    if (bytes > 0) entry->offset += (uint32_t)bytes;
    return bytes;
}

/* ── vfs_readdir: List a directory ──────────────────────────── */
vfs_node_t* vfs_readdir(const char* path, uint32_t index) {
    vfs_node_t* dir = vfs_resolve(path);
    if (!dir) return NULL;
    if (!dir->ops || !dir->ops->readdir) return NULL;
    return dir->ops->readdir(dir, index);
}

/* ── vfs_stat: Get file info ─────────────────────────────────── */
bool vfs_stat(const char* path, vfs_stat_t* stat) {
    vfs_node_t* node = vfs_resolve(path);
    if (!node) return false;
    stat->size  = node->size;
    stat->flags = node->flags;
    stat->inode = node->inode;
    int j = 0;
    while (node->name[j] && j < 255) { stat->name[j] = node->name[j]; j++; }
    stat->name[j] = '\0';
    return true;
}

/* ── vfs_seek: Move read/write position ─────────────────────── */
bool vfs_seek(int fd, uint32_t offset) {
    if (fd < 0 || fd >= MAX_FD || !fd_table[fd].in_use) return false;
    fd_table[fd].offset = offset;
    return true;
}
