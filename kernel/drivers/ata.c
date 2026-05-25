/*
 * MyOS — ATA/IDE Disk Driver
 * File: kernel/drivers/ata.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS ATA?
 *
 * ATA (Advanced Technology Attachment), also called IDE, is the
 * standard interface for connecting hard disks to x86 PCs.
 * QEMU emulates an ATA disk — perfect for our OS.
 *
 * PHYSICAL SETUP:
 *   - Two ATA "channels": Primary and Secondary
 *   - Each channel has two drives: Master and Slave
 *   - We use Primary Master (the first hard disk)
 *
 * I/O PORT MAP (Primary ATA channel):
 *   0x1F0 = Data Register         (read/write 16-bit data)
 *   0x1F1 = Error Register        (read errors after command)
 *   0x1F2 = Sector Count          (how many sectors to transfer)
 *   0x1F3 = LBA Low  (bits 0-7)
 *   0x1F4 = LBA Mid  (bits 8-15)
 *   0x1F5 = LBA High (bits 16-23)
 *   0x1F6 = Drive/Head Select     (drive + LBA bits 24-27)
 *   0x1F7 = Status (read) / Command (write)
 *   0x3F6 = Alternate Status / Device Control
 *
 * ATA COMMANDS:
 *   0x20 = READ SECTORS (with retry)
 *   0x30 = WRITE SECTORS
 *   0xEC = IDENTIFY (get drive info)
 *   0xE7 = FLUSH CACHE
 *
 * STATUS REGISTER BITS (0x1F7):
 *   Bit 7: BSY  — Drive is busy (wait until clear)
 *   Bit 6: DRDY — Drive is ready
 *   Bit 5: DF   — Drive fault
 *   Bit 4: SRV  — Service request
 *   Bit 3: DRQ  — Data Request (ready to transfer)
 *   Bit 2: CORR — Data corrected
 *   Bit 1: IDX  — Index mark
 *   Bit 0: ERR  — Error occurred
 *
 * LBA (Logical Block Addressing):
 *   Instead of CHS (Cylinder-Head-Sector — the old way),
 *   LBA treats the disk as a flat array of sectors numbered 0, 1, 2...
 *   Sector 0 = MBR, Sector 1 = our Stage 2, etc.
 *   LBA28 = 28-bit address → max 128GB (sufficient for us)
 *
 * SECTOR SIZE: 512 bytes (always, for ATA)
 *
 * ═══════════════════════════════════════════════════════════
 * HOW A READ WORKS:
 *
 *   1. Wait for BSY=0 (drive not busy)
 *   2. Write sector count to 0x1F2
 *   3. Write LBA address split across 0x1F3, 0x1F4, 0x1F5, 0x1F6
 *   4. Write command 0x20 to 0x1F7
 *   5. Wait for DRQ=1 (data ready)
 *   6. Read 256 × uint16_t words from 0x1F0 (= 512 bytes per sector)
 *   7. Repeat for each sector
 */

#include "ata.h"
#include "../kernel.h"

/* ── ATA Port Definitions ───────────────────────────────────── */
#define ATA_PRIMARY_BASE    0x1F0   /* Primary channel base port      */
#define ATA_PRIMARY_CTRL    0x3F6   /* Primary control port           */

#define ATA_REG_DATA        0x00    /* Offset from base: data         */
#define ATA_REG_ERROR       0x01    /* Error info                     */
#define ATA_REG_SECCOUNT    0x02    /* Sector count                   */
#define ATA_REG_LBA0        0x03    /* LBA bits 0-7                   */
#define ATA_REG_LBA1        0x04    /* LBA bits 8-15                  */
#define ATA_REG_LBA2        0x05    /* LBA bits 16-23                 */
#define ATA_REG_DRIVE       0x06    /* Drive select + LBA bits 24-27  */
#define ATA_REG_STATUS      0x07    /* Status (read)                  */
#define ATA_REG_COMMAND     0x07    /* Command (write)                */

/* ── ATA Status Bits ────────────────────────────────────────── */
#define ATA_SR_BSY          0x80    /* Drive Busy                     */
#define ATA_SR_DRDY         0x40    /* Drive Ready                    */
#define ATA_SR_DRQ          0x08    /* Data Request Ready             */
#define ATA_SR_ERR          0x01    /* Error                          */

/* ── ATA Commands ───────────────────────────────────────────── */
#define ATA_CMD_READ        0x20    /* Read sectors with retry        */
#define ATA_CMD_WRITE       0x30    /* Write sectors with retry       */
#define ATA_CMD_IDENTIFY    0xEC    /* Identify drive                 */
#define ATA_CMD_FLUSH       0xE7    /* Flush write cache to disk      */

/* ── Drive select values for 0x1F6 ─────────────────────────── */
#define ATA_MASTER          0xE0    /* 11100000: LBA mode, master     */
#define ATA_SLAVE           0xF0    /* 11110000: LBA mode, slave      */

/* ── Helper: Read ATA register ─────────────────────────────── */
static inline uint8_t ata_read_reg(uint8_t reg) {
    return inb(ATA_PRIMARY_BASE + reg);
}

static inline void ata_write_reg(uint8_t reg, uint8_t val) {
    outb(ATA_PRIMARY_BASE + reg, val);
}

/* ── ata_wait_bsy: Spin until BSY clears ───────────────────── */
static bool ata_wait_bsy(void) {
    uint32_t timeout = 100000;
    while (ata_read_reg(ATA_REG_STATUS) & ATA_SR_BSY) {
        if (--timeout == 0) return false;   /* Timeout — drive hung */
    }
    return true;
}

/* ── ata_wait_drq: Spin until DRQ set (data ready) ─────────── */
static bool ata_wait_drq(void) {
    uint32_t timeout = 100000;
    while (!(ata_read_reg(ATA_REG_STATUS) & ATA_SR_DRQ)) {
        if (ata_read_reg(ATA_REG_STATUS) & ATA_SR_ERR) return false;
        if (--timeout == 0) return false;
    }
    return true;
}

/* ── ata_400ns_delay: Give drive time to update status ──────── */
/*
 * Reading the alternate status register 4 times = ~400ns delay.
 * Required after sending a command before reading status.
 */
static void ata_400ns_delay(void) {
    inb(ATA_PRIMARY_CTRL);
    inb(ATA_PRIMARY_CTRL);
    inb(ATA_PRIMARY_CTRL);
    inb(ATA_PRIMARY_CTRL);
}

/* ── ata_init: Detect and initialize the ATA drive ─────────── */
bool ata_init(void) {
    /* Select master drive, poll status */
    outb(ATA_PRIMARY_BASE + ATA_REG_DRIVE, 0xA0);  /* Select master */
    ata_400ns_delay();

    /* Send IDENTIFY command */
    outb(ATA_PRIMARY_BASE + ATA_REG_COMMAND, ATA_CMD_IDENTIFY);
    ata_400ns_delay();

    /* Check if drive exists: status = 0 means no drive */
    if (ata_read_reg(ATA_REG_STATUS) == 0) {
        vga_puts_color("  [ATA] ", VGA_LRED);
        vga_puts("No drive found!\n");
        return false;
    }

    /* Wait for BSY to clear */
    if (!ata_wait_bsy()) {
        vga_puts_color("  [ATA] ", VGA_LRED);
        vga_puts("Drive timeout!\n");
        return false;
    }

    /* Check LBA1 and LBA2 — if non-zero, it's not ATA (it's ATAPI) */
    if (ata_read_reg(ATA_REG_LBA1) || ata_read_reg(ATA_REG_LBA2)) {
        vga_puts_color("  [ATA] ", VGA_LRED);
        vga_puts("ATAPI device (not ATA disk)\n");
        return false;
    }

    /* Wait for DRQ (IDENTIFY data ready) and read 256 words */
    if (!ata_wait_drq()) return false;

    uint16_t identify_data[256];
    for (int i = 0; i < 256; i++) {
        identify_data[i] = inw(ATA_PRIMARY_BASE + ATA_REG_DATA);
    }

    /*
     * IDENTIFY response (important fields):
     *   Word 60-61: Total 28-bit LBA sectors (words 60=low, 61=high)
     *   Word 83:    Bit 10 = LBA48 supported
     *   Word 100-103: Total 48-bit LBA sectors
     */
    uint32_t sectors = ((uint32_t)identify_data[61] << 16) | identify_data[60];

    vga_puts_color("  [ATA] ", VGA_CYAN);
    vga_puts("Drive detected: ");
    vga_put_int(sectors / 2048);   /* Convert sectors to MB */
    vga_puts(" MB (");
    vga_put_int(sectors);
    vga_puts(" sectors)\n");

    return true;
}

/* ── ata_read_sectors: Read N sectors starting at LBA ──────── */
/*
 * lba    = Logical Block Address (sector number, 0-indexed)
 * count  = Number of sectors to read (1-255)
 * buffer = Destination buffer (must be count * 512 bytes)
 *
 * Returns: true on success, false on error
 */
bool ata_read_sectors(uint32_t lba, uint8_t count, void* buffer) {
    if (!ata_wait_bsy()) return false;

    /*
     * Build the drive select byte for 0x1F6:
     *   Bit 7:   1 (always)
     *   Bit 6:   1 (LBA mode — use LBA not CHS)
     *   Bit 5:   1 (always)
     *   Bit 4:   0 (master) or 1 (slave)
     *   Bit 3-0: LBA bits 24-27
     *
     * 0xE0 | ((lba >> 24) & 0x0F) for master
     */
    ata_write_reg(ATA_REG_DRIVE,    ATA_MASTER | ((lba >> 24) & 0x0F));
    ata_write_reg(ATA_REG_SECCOUNT, count);
    ata_write_reg(ATA_REG_LBA0,     (uint8_t)(lba & 0xFF));
    ata_write_reg(ATA_REG_LBA1,     (uint8_t)((lba >> 8)  & 0xFF));
    ata_write_reg(ATA_REG_LBA2,     (uint8_t)((lba >> 16) & 0xFF));
    ata_write_reg(ATA_REG_COMMAND,  ATA_CMD_READ);

    uint16_t* buf = (uint16_t*)buffer;

    for (uint8_t s = 0; s < count; s++) {
        ata_400ns_delay();

        if (!ata_wait_bsy())  return false;
        if (!ata_wait_drq())  return false;

        /* Read 256 × 16-bit words = 512 bytes per sector */
        for (int i = 0; i < 256; i++) {
            buf[s * 256 + i] = inw(ATA_PRIMARY_BASE + ATA_REG_DATA);
        }
    }
    return true;
}

/* ── ata_write_sectors: Write N sectors starting at LBA ─────── */
bool ata_write_sectors(uint32_t lba, uint8_t count, const void* buffer) {
    if (!ata_wait_bsy()) return false;

    ata_write_reg(ATA_REG_DRIVE,    ATA_MASTER | ((lba >> 24) & 0x0F));
    ata_write_reg(ATA_REG_SECCOUNT, count);
    ata_write_reg(ATA_REG_LBA0,     (uint8_t)(lba & 0xFF));
    ata_write_reg(ATA_REG_LBA1,     (uint8_t)((lba >> 8)  & 0xFF));
    ata_write_reg(ATA_REG_LBA2,     (uint8_t)((lba >> 16) & 0xFF));
    ata_write_reg(ATA_REG_COMMAND,  ATA_CMD_WRITE);

    const uint16_t* buf = (const uint16_t*)buffer;

    for (uint8_t s = 0; s < count; s++) {
        ata_400ns_delay();

        if (!ata_wait_bsy())  return false;
        if (!ata_wait_drq())  return false;

        /* Write 256 × 16-bit words = 512 bytes per sector */
        for (int i = 0; i < 256; i++) {
            outw(ATA_PRIMARY_BASE + ATA_REG_DATA, buf[s * 256 + i]);
        }
    }

    /* Flush the write cache to ensure data is on disk */
    ata_write_reg(ATA_REG_COMMAND, ATA_CMD_FLUSH);
    ata_wait_bsy();

    return true;
}
