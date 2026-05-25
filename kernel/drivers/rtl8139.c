/*
 * MyOS — RTL8139 Network Card Driver
 * File: kernel/drivers/rtl8139.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS THE RTL8139?
 *
 * Realtek 8139 is a classic 100Mbps Fast Ethernet NIC.
 * Made in the late 1990s, it became famous for its Linux driver
 * (8139too.c) and its extreme simplicity.
 *
 * Why RTL8139 for our OS?
 *   - QEMU emulates it out of the box (-nic rtl8139)
 *   - Very simple register set (no complex DMA descriptors)
 *   - Well documented (datasheet is public)
 *   - Used as a teaching example in many OS textbooks
 *   - No firmware blobs needed
 *
 * ═══════════════════════════════════════════════════════════
 * RTL8139 REGISTER MAP (I/O port offsets from io_base):
 *
 *   0x00–0x05: MAC address (6 bytes, readable directly)
 *   0x0C:      MAR0 (Multicast Address Register 0)
 *   0x14:      RBSTART (Receive Buffer Start Address)
 *   0x37:      Command register (CR)
 *   0x38:      CAPR (Current Address of Packet Read)
 *   0x3A:      CBR  (Current Buffer Address — hardware write pointer)
 *   0x3C:      IMR  (Interrupt Mask Register)
 *   0x3E:      ISR  (Interrupt Status Register)
 *   0x40:      TCR  (Transmit Configuration Register)
 *   0x44:      RCR  (Receive Configuration Register)
 *   0x50:      MPC  (Missed Packet Counter)
 *   0x52:      9346CR (93C46 command register)
 *
 *   Transmit descriptors (4 transmit slots):
 *   0x20–0x2C: TSAD0–3 (Transmit Start Address of Descriptor)
 *   0x10–0x1C: TSD0–3  (Transmit Status of Descriptor)
 *
 * ═══════════════════════════════════════════════════════════
 * HOW RECEIVE WORKS (Rx Ring Buffer):
 *
 *   The RTL8139 uses a RING BUFFER for reception:
 *   1. We allocate a contiguous buffer (8KB + 16 bytes for wrap)
 *   2. Write its physical address to RBSTART
 *   3. When a packet arrives:
 *      a. NIC copies packet to current ring buffer position
 *      b. NIC sets bit in ISR (Interrupt Status Register)
 *      c. IRQ fires (if IMR bit is set)
 *   4. We read CAPR to know where the last packet starts
 *   5. Read the 4-byte header: [status][length]
 *   6. Read length bytes — that's the Ethernet frame
 *   7. Advance CAPR past the packet (+ padding to 4-byte boundary)
 *
 * RX PACKET HEADER (4 bytes prepended by hardware):
 *   Bits 0-15:  Status flags (ROK=bit0, FAE=bit1, CRC=bit2...)
 *   Bits 16-31: Packet length (includes the 4-byte header itself)
 *
 * ═══════════════════════════════════════════════════════════
 * HOW TRANSMIT WORKS (Tx Descriptors):
 *
 *   4 transmit descriptors (slots 0–3), round-robin.
 *   For each packet:
 *   1. Write packet to a transmit buffer
 *   2. Write buffer physical address to TSAD[slot]
 *   3. Write packet size + OWN bit to TSD[slot]
 *   4. NIC transmits the packet
 *   5. NIC clears OWN bit and sets TOK in ISR
 *
 * ═══════════════════════════════════════════════════════════
 * ETHERNET FRAME FORMAT (what we send/receive):
 *
 *   [Destination MAC: 6 bytes]
 *   [Source MAC:      6 bytes]
 *   [EtherType:       2 bytes]  0x0800=IPv4, 0x0806=ARP
 *   [Payload:         up to 1500 bytes]
 *   [FCS/CRC:         4 bytes]  ← hardware appends/strips this
 */

#include "rtl8139.h"
#include "pci.h"
#include "../kernel.h"
#include "../idt/idt.h"
#include "../drivers/pic.h"

/* ── RTL8139 Register Offsets ───────────────────────────────── */
#define RTL_MAC0        0x00    /* MAC address bytes 0-3        */
#define RTL_MAC4        0x04    /* MAC address bytes 4-5        */
#define RTL_MAR0        0x08    /* Multicast filter             */
#define RTL_TSD0        0x10    /* Tx status descriptor 0       */
#define RTL_TSAD0       0x20    /* Tx start address 0           */
#define RTL_RBSTART     0x30    /* Rx buffer start address      */
#define RTL_CMD         0x37    /* Command register             */
#define RTL_CAPR        0x38    /* Current address of pkt read  */
#define RTL_CBR         0x3A    /* Current buffer read address  */
#define RTL_IMR         0x3C    /* Interrupt mask register      */
#define RTL_ISR         0x3E    /* Interrupt status register    */
#define RTL_TCR         0x40    /* Tx configuration register    */
#define RTL_RCR         0x44    /* Rx configuration register    */
#define RTL_CONFIG1     0x52    /* Config register 1            */

/* ── Command Register Bits ──────────────────────────────────── */
#define CR_RST          0x10    /* Software Reset (self-clearing) */
#define CR_RE           0x08    /* Receiver Enable                */
#define CR_TE           0x04    /* Transmitter Enable             */
#define CR_BUFE         0x01    /* Rx Buffer Empty (read-only)    */

/* ── Interrupt Status/Mask Bits ────────────────────────────── */
#define ISR_ROK         0x0001  /* Rx OK                         */
#define ISR_RER         0x0002  /* Rx Error                      */
#define ISR_TOK         0x0004  /* Tx OK                         */
#define ISR_TER         0x0008  /* Tx Error                      */
#define ISR_RXOVW       0x0010  /* Rx buffer overflow            */
#define ISR_SERR        0x8000  /* System error                  */

/* ── Transmit Status Bits ───────────────────────────────────── */
#define TSD_OWN         0x2000  /* DMA operation complete (pkt is OURs) */
#define TSD_TOK         0x8000  /* Transmit OK                   */
#define TSD_SIZE_MASK   0x1FFF  /* Packet size field (bits 0-12) */

/* ── Receive Configuration ──────────────────────────────────── */
/*
 * RCR = Receive Configuration Register.
 * We accept: broadcast + multicast + physical match + promiscuous.
 * Promiscuous = accept ALL packets (useful for learning, debugging).
 * RBLEN = 00 → 8KB ring buffer
 * MXDMA = 111 → unlimited DMA burst size
 * WRAP  = 1   → allow DMA to wrap around ring buffer
 */
#define RCR_AAP         (1 << 0)    /* Accept All Packets (promiscuous)  */
#define RCR_APM         (1 << 1)    /* Accept Physical Match             */
#define RCR_AM          (1 << 2)    /* Accept Multicast                  */
#define RCR_AB          (1 << 3)    /* Accept Broadcast                  */
#define RCR_WRAP        (1 << 7)    /* Wrap (ring buffer mode)           */
#define RCR_MXDMA_UNL  (0x7 << 8)  /* Max DMA burst: unlimited          */
#define RCR_RBLEN_8K   (0 << 11)   /* Rx Buffer Length: 8KB             */
#define RCR_DEFAULT     (RCR_AB | RCR_APM | RCR_AM | RCR_WRAP | RCR_MXDMA_UNL | RCR_RBLEN_8K)

/* ── Buffer Sizes ───────────────────────────────────────────── */
#define RX_BUFFER_SIZE  (8192 + 16 + 1500)  /* 8KB + wrap extra    */
#define TX_BUFFER_SIZE  1536                 /* 1 max Ethernet frame*/

/* ── Driver state ───────────────────────────────────────────── */
static uint16_t   io_base = 0;          /* PCI BAR0 I/O port base */
static uint8_t    mac[6];               /* Our MAC address         */
static uint8_t    rx_buffer[RX_BUFFER_SIZE] __attribute__((aligned(4)));
static uint8_t    tx_buffers[4][TX_BUFFER_SIZE] __attribute__((aligned(4)));
static uint8_t    tx_slot = 0;          /* Current Tx descriptor   */
static uint16_t   rx_offset = 0;        /* Ring buffer read offset */

/* Packet receive callback (set by net stack) */
static rtl8139_rx_handler_t rx_callback = NULL;

/* ── Register accessors ─────────────────────────────────────── */
static inline uint8_t  rtl_r8 (uint8_t  reg) { return inb(io_base + reg); }
static inline uint16_t rtl_r16(uint8_t  reg) { return inw(io_base + reg); }
static inline void     rtl_w8 (uint8_t  reg, uint8_t  v) { outb(io_base + reg, v); }
static inline void     rtl_w16(uint8_t  reg, uint16_t v) { outw(io_base + reg, v); }

static inline uint32_t rtl_r32(uint8_t reg) {
    uint32_t r;
    __asm__ volatile ("inl %1, %0" : "=a"(r) : "dN"((uint16_t)(io_base + reg)));
    return r;
}
static inline void rtl_w32(uint8_t reg, uint32_t v) {
    __asm__ volatile ("outl %1, %0" : : "dN"((uint16_t)(io_base + reg)), "a"(v));
}

/* ── rtl8139_read_mac: Read MAC from hardware registers ──────── */
static void rtl8139_read_mac(void) {
    uint32_t mac_lo = rtl_r32(RTL_MAC0);
    uint16_t mac_hi = rtl_r16(RTL_MAC4);
    mac[0] = (mac_lo >>  0) & 0xFF;
    mac[1] = (mac_lo >>  8) & 0xFF;
    mac[2] = (mac_lo >> 16) & 0xFF;
    mac[3] = (mac_lo >> 24) & 0xFF;
    mac[4] = (mac_hi >>  0) & 0xFF;
    mac[5] = (mac_hi >>  8) & 0xFF;
}

/* ── rtl8139_irq_handler: Called on IRQ 11 (or whatever PCI assigns) */
static void rtl8139_irq_handler(registers_t* regs) {
    (void)regs;
    uint16_t status = rtl_r16(RTL_ISR);
    rtl_w16(RTL_ISR, status);   /* Acknowledge (write-to-clear) */

    if (status & ISR_ROK) {
        /* ── Process received packets ─────────────────────────
         *
         * The Rx ring buffer looks like:
         *   [4-byte header][packet bytes][padding to 4-byte boundary]
         *   [4-byte header][packet bytes][padding]
         *   ... (wraps around at 8KB)
         *
         * CAPR register: "Current Address of Packet Read"
         *   The NIC updates CBR as it writes packets.
         *   We read from rx_offset (= CAPR + 0x10).
         *
         * We keep reading until CBR (hardware write ptr) == CAPR (our read ptr).
         */
        while (!(rtl_r8(RTL_CMD) & CR_BUFE)) {
            /* Read the 4-byte hardware-prepended header */
            uint16_t* hdr = (uint16_t*)(rx_buffer + rx_offset);
            uint16_t pkt_status = hdr[0];
            uint16_t pkt_len    = hdr[1];   /* Includes 4-byte header + 4-byte CRC */

            if (!(pkt_status & 0x0001)) {
                /* Rx error — reset CAPR to CBR */
                rtl_w16(RTL_CAPR, rtl_r16(RTL_CBR) - 16);
                break;
            }

            /* Actual payload = pkt_len - 4 (CRC at end) */
            uint16_t data_len = pkt_len - 4;
            uint8_t* packet   = (uint8_t*)(rx_buffer + rx_offset + 4);

            /* Call the registered receive handler */
            if (rx_callback && data_len > 0 && data_len <= 1514) {
                rx_callback(packet, data_len);
            }

            /* Advance rx_offset past this packet (4-byte aligned) */
            rx_offset = (uint16_t)((rx_offset + pkt_len + 4 + 3) & ~3);
            rx_offset %= 8192;

            /* Tell hardware how far we've read (CAPR = rx_offset - 0x10) */
            rtl_w16(RTL_CAPR, rx_offset - 16);
        }
    }

    if (status & ISR_TOK) {
        /* Transmit OK — nothing to do for now */
    }

    if (status & (ISR_RER | ISR_TER | ISR_SERR)) {
        vga_puts_color("  [RTL8139] Error! ISR=", VGA_LRED);
        vga_put_hex(status);
        vga_putchar('\n');
    }
}

/* ── rtl8139_init: Initialize the RTL8139 ───────────────────── */
bool rtl8139_init(void) {
    /* ── Find the RTL8139 on the PCI bus ─────────────────────── */
    pci_device_t pci;
    if (!pci_find_device(PCI_VENDOR_REALTEK, PCI_DEVICE_RTL8139, &pci)) {
        vga_puts_color("  [RTL8139] ", VGA_LRED);
        vga_puts("Device not found on PCI bus\n");
        vga_puts("  (Start QEMU with: -nic rtl8139)\n");
        return false;
    }

    io_base = pci.io_base;
    if (!io_base) {
        vga_puts_color("  [RTL8139] ", VGA_LRED);
        vga_puts("Invalid I/O base address\n");
        return false;
    }

    vga_puts_color("  [RTL8139] ", VGA_CYAN);
    vga_puts("Found at PCI 0:"); vga_put_int(pci.dev);
    vga_puts(":0 I/O="); vga_put_hex(io_base);
    vga_puts(" IRQ="); vga_put_int(pci.irq);
    vga_putchar('\n');

    /* ── Enable PCI bus mastering (for DMA) ─────────────────── */
    pci_enable_busmaster(pci.bus, pci.dev, pci.fn);

    /* ── Software Reset ─────────────────────────────────────── */
    rtl_w8(RTL_CMD, CR_RST);
    uint32_t timeout = 100000;
    while ((rtl_r8(RTL_CMD) & CR_RST) && --timeout);
    if (!timeout) {
        vga_puts_color("  [RTL8139] Reset timeout!\n", VGA_LRED);
        return false;
    }

    /* ── Unlock config registers ─────────────────────────────── */
    rtl_w8(RTL_CONFIG1, 0x00);

    /* ── Read MAC address ────────────────────────────────────── */
    rtl8139_read_mac();

    vga_puts_color("  [RTL8139] ", VGA_CYAN);
    vga_puts("MAC: ");
    for (int i = 0; i < 6; i++) {
        /* Print each byte as two hex digits */
        uint8_t b = mac[i];
        static const char hex[] = "0123456789ABCDEF";
        vga_putchar(hex[b >> 4]);
        vga_putchar(hex[b & 0xF]);
        if (i < 5) vga_putchar(':');
    }
    vga_putchar('\n');

    /* ── Set up Rx ring buffer ───────────────────────────────── */
    rtl_w32(RTL_RBSTART, (uint32_t)rx_buffer);
    rx_offset = 0;

    /* ── Accept all multicast (MAR0-MAR7 = 0xFF) ────────────── */
    rtl_w32(RTL_MAR0 + 0, 0xFFFFFFFF);
    rtl_w32(RTL_MAR0 + 4, 0xFFFFFFFF);

    /* ── Set Interrupt Mask ──────────────────────────────────── */
    rtl_w16(RTL_IMR, ISR_ROK | ISR_TOK | ISR_RER | ISR_TER);

    /* ── Configure Tx ───────────────────────────────────────── */
    /* TCR: auto-retry=0, max DMA burst=2048, IFG=standard */
    rtl_w32(RTL_TCR, 0x03000700);

    /* ── Configure Rx ───────────────────────────────────────── */
    rtl_w32(RTL_RCR, RCR_DEFAULT);

    /* ── Enable Rx + Tx ─────────────────────────────────────── */
    rtl_w8(RTL_CMD, CR_RE | CR_TE);

    /* ── Register IRQ handler ───────────────────────────────── */
    /*
     * QEMU assigns IRQ 11 (or sometimes 10) to the RTL8139.
     * PCI IRQs map to INT 32+IRQ = INT 43 for IRQ 11.
     * We register our handler for the IRQ the PCI reports.
     */
    extern void irq_register_handler(uint8_t irq, void (*handler)(registers_t*));
    irq_register_handler(pci.irq, rtl8139_irq_handler);

    vga_puts_color("  [RTL8139] ", VGA_LGREEN);
    vga_puts("Ready — 100Mbps Ethernet\n");
    return true;
}

/* ── rtl8139_send: Transmit a raw Ethernet frame ────────────── */
bool rtl8139_send(const void* data, uint16_t length) {
    if (length > 1514) return false;    /* Max Ethernet payload */
    if (!io_base) return false;

    /* Copy to the current Tx buffer (we need a DMA-accessible copy) */
    const uint8_t* src = (const uint8_t*)data;
    uint8_t* dst = tx_buffers[tx_slot];
    for (uint16_t i = 0; i < length; i++) dst[i] = src[i];
    /* Pad to minimum Ethernet frame size (60 bytes) */
    while (length < 60) dst[length++] = 0;

    /* Write buffer address to TSAD */
    rtl_w32(RTL_TSAD0 + tx_slot * 4, (uint32_t)dst);
    /* Write length + clear OWN bit (NIC will set OWN when it starts) */
    rtl_w32(RTL_TSD0  + tx_slot * 4, length & TSD_SIZE_MASK);

    /* Move to next slot (round-robin 0→1→2→3→0) */
    tx_slot = (tx_slot + 1) & 3;
    return true;
}

/* ── Getters ─────────────────────────────────────────────────── */
const uint8_t* rtl8139_get_mac(void) { return mac; }

void rtl8139_set_rx_handler(rtl8139_rx_handler_t handler) {
    rx_callback = handler;
}
