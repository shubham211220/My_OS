#ifndef PCI_H
#define PCI_H
#include "../kernel.h"

typedef struct {
    uint8_t  bus, dev, fn;
    uint16_t vendor, device;
    uint16_t io_base;       /* I/O port base (BAR0, if bit 0 = 1) */
    uint32_t mem_base;      /* Memory base (BAR0, if bit 0 = 0)   */
    uint8_t  irq;
} pci_device_t;

uint32_t pci_read32 (uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg);
uint16_t pci_read16 (uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg);
void     pci_write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint32_t val);
void     pci_write16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t reg, uint16_t val);
void     pci_enable_busmaster(uint8_t bus, uint8_t dev, uint8_t fn);
bool     pci_find_device(uint16_t vendor, uint16_t device, pci_device_t* result);
void     pci_scan_all(void);

/* Well-known PCI IDs we care about */
#define PCI_VENDOR_REALTEK   0x10EC
#define PCI_DEVICE_RTL8139   0x8139

#endif
