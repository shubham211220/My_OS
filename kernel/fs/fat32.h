#ifndef FAT32_H
#define FAT32_H
#include "../kernel.h"
#include "vfs.h"

/*
 * Initialize FAT32 driver and mount the partition.
 * partition_lba = LBA sector where the FAT32 partition starts.
 * Returns a root directory vfs_node_t ready to pass to vfs_mount().
 * Returns NULL on failure.
 */
vfs_node_t* fat32_init(uint32_t partition_lba);

#endif
