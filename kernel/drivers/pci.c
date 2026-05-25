/*
 * MyOS — PCI Bus Driver
 * File: kernel/drivers/pci.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS PCI?
 *
 * PCI (Peripheral Component Interconnect) is the bus that
 * connects most hardware devices to the CPU:
 *   - Network cards (NIC)
 *   - Sound cards
 *   - USB controllers
 *   - Storage controllers (SATA, NVMe)
 *   - Graphics cards
 *
 * Each PCI device has a unique address: Bus:Device:Function (BDF).
 *   Bus:      0–255  (most systems use bus 0 for everything)
 *   Device:   0–31   (slots on that bus)
 *   Function: 0–7    (multi-function devices, e.g. sound card with MIDI)
 *
 * ═══════════════════════════════════════════════════════════
 * PCI CONFIGURATION SPACE:
 *
 * Every PCI device has a 256-byte "configuration space" containing:
 *   Offset 0x00: Vendor ID   (0xFFFF = no device)
 *   Offset 0x02: Device ID
 *   Offset 0x04: Command register
 *   Offset 0x06: Status register
 *   Offset 0x08: Revision ID
 *   Offset 0x09: Prog IF
 *   Offset 0x0A: Subclass
 *   Offset 0x0B: Class code (0x02 = Network)
 *   Offset 0x0C: Cache line size
 *   Offset 0x0D: Latency timer
 *   Offset 0x0E: Header type
 *   Offset 0x10–0x27: BAR0–BAR5 (Base Address Registers)
 *   Offset 0x3C: Interrupt line (IRQ number)
 *   Offset 0x3D: Interrupt pin
 *
 * BAR (Base Address Register):
 *   Bit 0 = 0: Memory-mapped I/O (MMIO) address
 *   Bit 0 = 1: Port I/O (PIO) address — what RTL8139 uses
 *
 * ═══════════════════════════════════════════════════════════
 * HOW TO ACCESS PCI CONFIGURATION SPACE:
 *
 * Two I/O ports:
 *   0xCF8 = CONFIG_ADDRESS (write the address you want to read)
 *   0xCFC = CONFIG_DATA    (read/write the data)
 *
 * Address format for CONFIG_ADDRESS (32-bit):
 *   Bit 31:    Enable bit (must be 1)
 *   Bits 16-23: Bus number
 *   Bits 11-15: Device number
 *   Bits  8-10: Function number
 *   Bits  2-7:  Register offset (must be 4-byte aligned)
 *   Bits  0-1:  Always 0
 *
 * Example: Read Vendor ID (offset 0) of device 0:0:0:
 *   outl(0xCF8, 0x80000000)  → enable=1, bus=0, dev=0, fn=0, reg=0
 *   inl(0xCFC)               → returns [DeviceID:VendorID]
 */

#include "pci.h"
#include "../kernel.h"

/* ── PCI Configuration Ports ────────────────────────────────── */
#define PCI_CONFIG_ADDR  0xCF8
#define PCI_CONFIG_DATA  0xCFC

/* ── 32-bit port I/O (PCI requires 32-bit reads) ────────────── */
static inline uint32_t inl(uint16_t port) {
    uint32_t result;
    __asm__ volatile ("inl %1, %0" : "=a"(result) : "dN"(port));
    return result;
}
static inline void outl(uint16_t port, uint32_t value) {
    __asm__ volatile ("outl %1, %0" : : "dN"(port), "a"(value));
}

/* ── pci_config_addr: Build the CONFIG_ADDRESS value ────────── */
static uint32_t pci_config_addr(uint8_t bus, uint8_t dev,
                                 uint8_t fn, uint8_t reg) {
    return (1U << 31)           /* Enable bit      */
         | ((uint32_t)bus  << 16)
         | ((uint32_t)dev  << 11)
         | ((uint32_t)fn   <<  8)
         | (reg & 0xFC);        /* Align to 4 bytes */
}

/* ── pci_read32: Read a 32-bit config register ─────────────── */
uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg) {
    outl(PCI_CONFIG_ADDR, pci_config_addr(bus, dev, fn, reg));
    return inl(PCI_CONFIG_DATA);
}

/* ── pci_read16: Read a 16-bit config register ─────────────── */
uint16_t pci_read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg) {
    uint32_t val = pci_read32(bus, dev, fn, reg & ~3);
    return (uint16_t)(val >> ((reg & 2) * 8));
}

/* ── pci_write32: Write a 32-bit config register ───────────── */
void pci_write32(uint8_t bus, uint8_t dev, uint8_t fn,
                  uint8_t reg, uint32_t value) {
    outl(PCI_CONFIG_ADDR, pci_config_addr(bus, dev, fn, reg));
    outl(PCI_CONFIG_DATA, value);
}

/* ── pci_write16: Write a 16-bit config register ───────────── */
void pci_write16(uint8_t bus, uint8_t dev, uint8_t fn,
                  uint8_t reg, uint16_t value) {
    uint32_t v = pci_read32(bus, dev, fn, reg & ~3);
    uint8_t shift = (reg & 2) * 8;
    v &= ~(0xFFFF << shift);
    v |= (uint32_t)value << shift;
    pci_write32(bus, dev, fn, reg & ~3, v);
}

/* ── pci_enable_busmaster: Allow device to DMA ──────────────── */
/*
 * "Bus mastering" lets the device write directly to RAM (DMA).
 * The RTL8139 needs this to receive packets into our buffer.
 * Set bit 2 of the Command register (offset 0x04).
 */
void pci_enable_busmaster(uint8_t bus, uint8_t dev, uint8_t fn) {
    uint16_t cmd = pci_read16(bus, dev, fn, 0x04);
    cmd |= (1 << 2);    /* Bus Master Enable */
    cmd |= (1 << 0);    /* I/O Space Enable  */
    pci_write16(bus, dev, fn, 0x04, cmd);
}

/* ── pci_find_device: Scan bus 0 for a specific vendor/device ─ */
/*
 * Brute-force scan of bus 0, devices 0-31, function 0.
 * Returns true and fills 'result' if found.
 *
 * In a real OS we'd do a recursive scan of all buses (multi-bus
 * enumeration via bridge devices). For QEMU, bus 0 has everything.
 */
bool pci_find_device(uint16_t vendor_id, uint16_t device_id,
                      pci_device_t* result) {
    for (uint8_t dev = 0; dev < 32; dev++) {
        uint32_t id = pci_read32(0, dev, 0, 0x00);
        uint16_t vid = (uint16_t)(id & 0xFFFF);
        uint16_t did = (uint16_t)(id >> 16);

        if (vid == 0xFFFF) continue;    /* No device */

        if (vid == vendor_id && did == device_id) {
            result->bus    = 0;
            result->dev    = dev;
            result->fn     = 0;
            result->vendor = vid;
            result->device = did;

            /* Read BAR0 (I/O base address for RTL8139) */
            uint32_t bar0 = pci_read32(0, dev, 0, 0x10);
            if (bar0 & 1) {
                result->io_base = (uint16_t)(bar0 & ~3); /* Strip flag bits */
            } else {
                result->io_base = 0;
                result->mem_base = bar0 & ~0xF;
            }

            /* IRQ line */
            result->irq = (uint8_t)(pci_read32(0, dev, 0, 0x3C) & 0xFF);

            return true;
        }
    }
    return false;
}

/* ── pci_scan_all: Print all detected PCI devices ───────────── */
void pci_scan_all(void) {
    vga_puts_color("\n  PCI devices (bus 0):\n", VGA_YELLOW);
    vga_puts_color("  VendorID  DeviceID  Class  IRQ  BAR0\n", VGA_WHITE);
    vga_puts_color("  ────────  ────────  ─────  ───  ────\n", VGA_WHITE);

    for (uint8_t dev = 0; dev < 32; dev++) {
        uint32_t id = pci_read32(0, dev, 0, 0x00);
        if ((id & 0xFFFF) == 0xFFFF) continue;

        uint16_t vendor = id & 0xFFFF;
        uint16_t device = id >> 16;
        uint32_t class_raw = pci_read32(0, dev, 0, 0x08);
        uint8_t  class_code = (uint8_t)(class_raw >> 24);
        uint8_t  irq   = (uint8_t)(pci_read32(0, dev, 0, 0x3C) & 0xFF);
        uint32_t bar0  = pci_read32(0, dev, 0, 0x10);

        vga_puts("  0x"); vga_put_hex(vendor);
        vga_puts("   0x"); vga_put_hex(device);
        vga_puts("     0x"); vga_put_hex(class_code);
        vga_puts("   "); vga_put_int(irq);
        vga_puts("  0x"); vga_put_hex(bar0 & ~0xF);
        vga_putchar('\n');
    }
}
