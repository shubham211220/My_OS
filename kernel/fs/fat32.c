/*
 * MyOS — FAT32 Filesystem Driver
 * File: kernel/fs/fat32.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS FAT32?
 *
 * FAT = File Allocation Table. Invented by Microsoft in 1977.
 * FAT32 (1996) is still used everywhere: USB drives, SD cards,
 * embedded systems. Simple, well-documented, perfect for learning.
 *
 * FAT32 DISK LAYOUT:
 *
 *   ┌───────────────────────────────────────────────────┐
 *   │ Sector 0: MBR + Partition Table                   │
 *   ├───────────────────────────────────────────────────┤
 *   │ FAT32 Partition starts here:                      │
 *   │   Sector 0: Boot Sector (BPB — BIOS Parameter     │
 *   │             Block). Contains FAT32 metadata.      │
 *   │   Sector 6: FSInfo Sector (free cluster count)    │
 *   ├───────────────────────────────────────────────────┤
 *   │ FAT Region: Two copies of the File Allocation     │
 *   │   Table (FAT1 and FAT2). Each entry = 4 bytes.    │
 *   │   Entry N tells you: "after cluster N, go to      │
 *   │   cluster [FAT[N]]". 0x0FFFFFFF = end of chain.   │
 *   ├───────────────────────────────────────────────────┤
 *   │ Data Region: Clusters 2, 3, 4, ...               │
 *   │   Each cluster = sectors_per_cluster × 512 bytes  │
 *   │   Usually 4KB, 8KB, or 32KB per cluster.         │
 *   │   Cluster 2 = root directory (by definition)      │
 *   └───────────────────────────────────────────────────┘
 *
 * ═══════════════════════════════════════════════════════════
 * THE BOOT SECTOR (BPB — BIOS Parameter Block):
 *
 *   Offset 0:   Jump instruction (3 bytes) + OEM name (8 bytes)
 *   Offset 11:  Bytes per sector (usually 512)
 *   Offset 13:  Sectors per cluster
 *   Offset 14:  Reserved sector count (where FAT starts)
 *   Offset 16:  Number of FATs (usually 2)
 *   Offset 32:  Total sectors (32-bit)
 *   Offset 36:  Sectors per FAT (FAT32 only)
 *   Offset 44:  Root cluster (usually 2)
 *   Offset 71:  Volume label (11 bytes)
 *
 * ═══════════════════════════════════════════════════════════
 * DIRECTORY ENTRIES (32 bytes each):
 *
 *   Offset 0:   Filename (8 bytes, space-padded)
 *   Offset 8:   Extension (3 bytes, space-padded) — "8.3 format"
 *   Offset 11:  Attributes (read-only, hidden, system, dir...)
 *   Offset 20:  First cluster HIGH (16 bits)
 *   Offset 22:  Created time, date, modified time, date
 *   Offset 26:  First cluster LOW (16 bits)
 *   Offset 28:  File size (32 bits)
 *
 *   Special first byte:
 *     0x00 = This entry and all following are empty (stop scanning)
 *     0xE5 = This entry was deleted (skip it)
 *     0x2E = Dot entry ("." or "..") — current/parent directory
 *
 * ═══════════════════════════════════════════════════════════
 * THE FAT (File Allocation Table):
 *
 *   Array of 32-bit values. Index = cluster number.
 *   Value = next cluster in this file's chain.
 *
 *   Example: file uses clusters 5 → 8 → 12 → END
 *     FAT[5]  = 8
 *     FAT[8]  = 12
 *     FAT[12] = 0x0FFFFFFF  (end of file marker)
 *
 *   Special values:
 *     0x00000000 = Free cluster (available to allocate)
 *     0x0FFFFFF7 = Bad cluster (don't use)
 *     0x0FFFFFF8–0x0FFFFFFF = End of chain
 *
 * ═══════════════════════════════════════════════════════════
 * READING A FILE:
 *   1. Find the file's directory entry → get first_cluster
 *   2. Read that cluster's data
 *   3. Look up FAT[first_cluster] → next_cluster
 *   4. Read next cluster's data
 *   5. Repeat until FAT value = 0x0FFFFFFF
 */

#include "fat32.h"
#include "vfs.h"
#include "../drivers/ata.h"
#include "../kernel.h"
#include "../memory/heap.h"

/* ── FAT32 Boot Sector (BPB) — matches disk layout exactly ─── */
typedef struct {
    uint8_t  jump_boot[3];          /* Jump instruction          */
    uint8_t  oem_name[8];           /* OEM name                  */
    uint16_t bytes_per_sector;      /* Usually 512               */
    uint8_t  sectors_per_cluster;   /* Cluster size              */
    uint16_t reserved_sectors;      /* Sectors before FAT        */
    uint8_t  num_fats;              /* Number of FATs (2)        */
    uint16_t root_entry_count;      /* 0 for FAT32               */
    uint16_t total_sectors_16;      /* 0 for FAT32               */
    uint8_t  media_type;
    uint16_t sectors_per_fat_16;    /* 0 for FAT32               */
    uint16_t sectors_per_track;
    uint16_t num_heads;
    uint32_t hidden_sectors;
    uint32_t total_sectors_32;
    /* FAT32 extended BPB: */
    uint32_t sectors_per_fat_32;    /* FAT size in sectors       */
    uint16_t ext_flags;
    uint16_t fs_version;
    uint32_t root_cluster;          /* First cluster of root dir */
    uint16_t fs_info_sector;
    uint16_t backup_boot_sector;
    uint8_t  reserved[12];
    uint8_t  drive_number;
    uint8_t  reserved1;
    uint8_t  boot_signature;
    uint32_t volume_id;
    uint8_t  volume_label[11];
    uint8_t  fs_type[8];            /* "FAT32   "                */
} __attribute__((packed)) fat32_bpb_t;

/* ── FAT32 Directory Entry (32 bytes) ───────────────────────── */
typedef struct {
    uint8_t  name[8];               /* Filename, space-padded    */
    uint8_t  ext[3];                /* Extension, space-padded   */
    uint8_t  attr;                  /* Attribute flags           */
    uint8_t  reserved;
    uint8_t  crt_time_tenth;
    uint16_t crt_time;
    uint16_t crt_date;
    uint16_t acc_date;
    uint16_t cluster_hi;            /* High 16 bits of cluster   */
    uint16_t wrt_time;
    uint16_t wrt_date;
    uint16_t cluster_lo;            /* Low 16 bits of cluster    */
    uint32_t file_size;
} __attribute__((packed)) fat32_dirent_t;

/* ── Directory entry attribute flags ────────────────────────── */
#define FAT_ATTR_READ_ONLY  0x01
#define FAT_ATTR_HIDDEN     0x02
#define FAT_ATTR_SYSTEM     0x04
#define FAT_ATTR_VOLUME_ID  0x08
#define FAT_ATTR_DIRECTORY  0x10
#define FAT_ATTR_ARCHIVE    0x20
#define FAT_ATTR_LFN        0x0F    /* Long File Name entry (skip these) */

/* ── FAT32 filesystem instance ──────────────────────────────── */
typedef struct {
    fat32_bpb_t bpb;            /* Boot sector data          */
    uint32_t    fat_start;      /* LBA of FAT region         */
    uint32_t    data_start;     /* LBA of data region        */
    uint32_t    cluster_size;   /* Bytes per cluster         */
    uint32_t    partition_lba;  /* Where the partition starts*/
} fat32_fs_t;

/* ── FAT32 file-specific data attached to a vfs_node ────────── */
typedef struct {
    fat32_fs_t* fs;             /* Filesystem this file belongs to */
    uint32_t    first_cluster;  /* Starting cluster of file data   */
} fat32_file_data_t;

/* ── cluster_to_lba: Convert cluster number to disk sector ──── */
static uint32_t cluster_to_lba(fat32_fs_t* fs, uint32_t cluster) {
    /*
     * cluster 2 = first cluster in data region (by FAT convention)
     * Each cluster before the data region is "virtual" (0 and 1 unused).
     *
     * LBA = data_start + (cluster - 2) * sectors_per_cluster
     */
    return fs->data_start + (cluster - 2) * fs->bpb.sectors_per_cluster;
}

/* ── fat_get_next_cluster: Follow FAT chain ─────────────────── */
static uint32_t fat_get_next_cluster(fat32_fs_t* fs, uint32_t cluster) {
    /*
     * FAT entry for cluster N:
     *   Byte offset in FAT = N × 4
     *   Sector in FAT = (N × 4) / 512
     *   Byte offset within that sector = (N × 4) % 512
     */
    uint32_t fat_offset  = cluster * 4;
    uint32_t fat_sector  = fs->fat_start + fat_offset / 512;
    uint32_t fat_index   = (fat_offset % 512) / 4;

    uint8_t sector_buf[512];
    if (!ata_read_sectors(fat_sector, 1, sector_buf)) return 0x0FFFFFFF;

    uint32_t* fat_table = (uint32_t*)sector_buf;
    return fat_table[fat_index] & 0x0FFFFFFF;  /* Mask top 4 bits */
}

/* ── fat32_read_cluster: Read one cluster into buffer ────────── */
static bool fat32_read_cluster(fat32_fs_t* fs, uint32_t cluster, uint8_t* buffer) {
    uint32_t lba = cluster_to_lba(fs, cluster);
    return ata_read_sectors(lba, fs->bpb.sectors_per_cluster, buffer);
}

/* ── name_matches_8_3: Compare a name to a FAT 8.3 entry ────── */
/*
 * FAT stores names in 8.3 format, uppercase, space-padded.
 * "hello.txt" in FAT is stored as: "HELLO   TXT"
 * We compare case-insensitively.
 */
static bool name_matches_8_3(const uint8_t* fat_name, const uint8_t* fat_ext,
                               const char* name) {
    /* Convert FAT 8.3 to a "name.ext" string for comparison */
    char fat_str[13];
    int i = 0, j = 0;

    /* Copy name (strip trailing spaces) */
    while (i < 8 && fat_name[i] != ' ') fat_str[j++] = fat_name[i++];
    i = 0;

    /* Check if there's a non-space extension */
    bool has_ext = (fat_ext[0] != ' ');
    if (has_ext) {
        fat_str[j++] = '.';
        while (i < 3 && fat_ext[i] != ' ') fat_str[j++] = fat_ext[i++];
    }
    fat_str[j] = '\0';

    /* Case-insensitive comparison */
    int k = 0;
    while (fat_str[k] && name[k]) {
        char a = fat_str[k];
        char b = name[k];
        /* Uppercase both */
        if (a >= 'a' && a <= 'z') a -= 32;
        if (b >= 'a' && b <= 'z') b -= 32;
        if (a != b) return false;
        k++;
    }
    return fat_str[k] == '\0' && name[k] == '\0';
}

/* ── fat32_build_name: Convert 8.3 entry to printable name ──── */
static void fat32_build_name(const fat32_dirent_t* entry, char* out) {
    int j = 0;
    for (int i = 0; i < 8 && entry->name[i] != ' '; i++) {
        out[j++] = entry->name[i];
    }
    if (entry->ext[0] != ' ') {
        out[j++] = '.';
        for (int i = 0; i < 3 && entry->ext[i] != ' '; i++) {
            out[j++] = entry->ext[i];
        }
    }
    out[j] = '\0';
}

/* ── VFS operations for FAT32 files ─────────────────────────── */

static int32_t fat32_read(vfs_node_t* node, uint32_t offset,
                           uint32_t size, void* buffer) {
    fat32_file_data_t* fdata = (fat32_file_data_t*)node->fs_data;
    fat32_fs_t*        fs    = fdata->fs;

    if (offset >= node->size) return 0;
    if (offset + size > node->size) size = node->size - offset;

    uint32_t cluster_size = fs->cluster_size;
    uint32_t cluster      = fdata->first_cluster;
    uint32_t bytes_read   = 0;
    uint32_t cur_offset   = 0;

    uint8_t* cluster_buf  = (uint8_t*)kmalloc(cluster_size);
    if (!cluster_buf) return -1;

    uint8_t* out = (uint8_t*)buffer;

    /* Walk the cluster chain */
    while (cluster < 0x0FFFFFF8 && bytes_read < size) {
        if (!fat32_read_cluster(fs, cluster, cluster_buf)) break;

        uint32_t cluster_end = cur_offset + cluster_size;

        if (cluster_end > offset && cur_offset < offset + size) {
            /* This cluster has data we need */
            uint32_t start = (offset > cur_offset) ? (offset - cur_offset) : 0;
            uint32_t end   = cluster_size;
            if (cur_offset + end > offset + size)
                end = (offset + size) - cur_offset;

            uint32_t copy_size = end - start;
            for (uint32_t i = 0; i < copy_size; i++)
                out[bytes_read + i] = cluster_buf[start + i];

            bytes_read += copy_size;
        }

        cur_offset += cluster_size;
        cluster = fat_get_next_cluster(fs, cluster);
    }

    kfree(cluster_buf);
    return (int32_t)bytes_read;
}

static vfs_node_t* fat32_readdir(vfs_node_t* dir_node, uint32_t index);

static vfs_ops_t fat32_file_ops = {
    .read    = fat32_read,
    .write   = NULL,        /* Write support — Phase 6 extension */
    .open    = NULL,
    .close   = NULL,
    .readdir = fat32_readdir,
};

/* ── fat32_readdir: List directory contents ─────────────────── */
static vfs_node_t* fat32_readdir(vfs_node_t* dir_node, uint32_t index) {
    fat32_file_data_t* fdata = (fat32_file_data_t*)dir_node->fs_data;
    fat32_fs_t*        fs    = fdata->fs;

    uint32_t cluster_size = fs->cluster_size;
    uint32_t cluster      = fdata->first_cluster;

    uint8_t* cluster_buf = (uint8_t*)kmalloc(cluster_size);
    if (!cluster_buf) return NULL;

    uint32_t entry_count = 0;
    uint32_t entries_per_cluster = cluster_size / sizeof(fat32_dirent_t);

    while (cluster < 0x0FFFFFF8) {
        if (!fat32_read_cluster(fs, cluster, cluster_buf)) break;

        fat32_dirent_t* entries = (fat32_dirent_t*)cluster_buf;

        for (uint32_t i = 0; i < entries_per_cluster; i++) {
            fat32_dirent_t* e = &entries[i];

            if (e->name[0] == 0x00) goto done;      /* No more entries */
            if (e->name[0] == 0xE5) continue;        /* Deleted entry   */
            if ((e->attr & FAT_ATTR_LFN) == FAT_ATTR_LFN) continue; /* LFN */
            if (e->attr & FAT_ATTR_VOLUME_ID) continue;  /* Volume label */

            if (entry_count == index) {
                /* Build a vfs_node for this entry */
                vfs_node_t* node = (vfs_node_t*)kmalloc(sizeof(vfs_node_t));
                if (!node) { kfree(cluster_buf); return NULL; }

                fat32_build_name(e, node->name);
                node->size  = e->file_size;
                node->inode = entry_count;
                node->flags = (e->attr & FAT_ATTR_DIRECTORY) ? VFS_DIRECTORY : VFS_FILE;
                node->ops   = &fat32_file_ops;

                fat32_file_data_t* ndata = (fat32_file_data_t*)kmalloc(sizeof(fat32_file_data_t));
                if (!ndata) { kfree(node); kfree(cluster_buf); return NULL; }

                ndata->fs            = fs;
                ndata->first_cluster = ((uint32_t)e->cluster_hi << 16) | e->cluster_lo;
                /* Handle root directory's ".." pointing to cluster 0 */
                if (ndata->first_cluster == 0) ndata->first_cluster = fs->bpb.root_cluster;
                node->fs_data = ndata;

                kfree(cluster_buf);
                return node;
            }
            entry_count++;
        }
        cluster = fat_get_next_cluster(fs, cluster);
    }

done:
    kfree(cluster_buf);
    return NULL;    /* Index out of range */
}

/* ── fat32_init: Mount a FAT32 partition ────────────────────── */
/*
 * partition_lba = the LBA sector where the FAT32 partition begins.
 * Returns a vfs_node_t representing the root directory, ready to mount.
 */
vfs_node_t* fat32_init(uint32_t partition_lba) {
    /* Read the boot sector (BPB) */
    uint8_t boot_sector[512];
    if (!ata_read_sectors(partition_lba, 1, boot_sector)) {
        vga_puts_color("  [FAT32] ", VGA_LRED);
        vga_puts("Failed to read boot sector!\n");
        return NULL;
    }

    fat32_fs_t* fs = (fat32_fs_t*)kmalloc(sizeof(fat32_fs_t));
    if (!fs) return NULL;

    /* Copy BPB from boot sector */
    fat32_bpb_t* bpb_src = (fat32_bpb_t*)boot_sector;
    for (uint32_t i = 0; i < sizeof(fat32_bpb_t); i++)
        ((uint8_t*)&fs->bpb)[i] = ((uint8_t*)bpb_src)[i];

    fs->partition_lba = partition_lba;

    /* Verify it's FAT32 by checking the FS type string */
    /* "FAT32   " at offset 82 in BPB */
    if (fs->bpb.fs_type[0] != 'F' || fs->bpb.fs_type[1] != 'A' ||
        fs->bpb.fs_type[2] != 'T' || fs->bpb.fs_type[3] != '3') {
        /* Not necessarily fatal — QEMU might not set this exactly */
        /* Try to verify another way: sectors_per_fat_32 > 0 */
        if (fs->bpb.sectors_per_fat_32 == 0) {
            vga_puts_color("  [FAT32] ", VGA_LRED);
            vga_puts("Not a FAT32 partition!\n");
            kfree(fs);
            return NULL;
        }
    }

    /* Calculate key locations */
    fs->fat_start    = partition_lba + fs->bpb.reserved_sectors;
    uint32_t fat_size_sectors = fs->bpb.num_fats * fs->bpb.sectors_per_fat_32;
    fs->data_start   = fs->fat_start + fat_size_sectors;
    fs->cluster_size = fs->bpb.sectors_per_cluster * fs->bpb.bytes_per_sector;

    vga_puts_color("  [FAT32] ", VGA_CYAN);
    vga_puts("Partition mounted\n");
    vga_puts("         Cluster size:  "); vga_put_int(fs->cluster_size); vga_puts(" bytes\n");
    vga_puts("         FAT start LBA: "); vga_put_int(fs->fat_start); vga_putchar('\n');
    vga_puts("         Data start LBA:"); vga_put_int(fs->data_start); vga_putchar('\n');
    vga_puts("         Root cluster:  "); vga_put_int(fs->bpb.root_cluster); vga_putchar('\n');

    /* Build VFS node for the root directory */
    vfs_node_t* root = (vfs_node_t*)kmalloc(sizeof(vfs_node_t));
    if (!root) { kfree(fs); return NULL; }

    root->name[0] = '/'; root->name[1] = '\0';
    root->flags   = VFS_DIRECTORY;
    root->size    = 0;
    root->inode   = fs->bpb.root_cluster;
    root->ops     = &fat32_file_ops;

    fat32_file_data_t* rdata = (fat32_file_data_t*)kmalloc(sizeof(fat32_file_data_t));
    if (!rdata) { kfree(root); kfree(fs); return NULL; }

    rdata->fs            = fs;
    rdata->first_cluster = fs->bpb.root_cluster;
    root->fs_data        = rdata;

    return root;
}
