/*
 * MyOS — GDT (Global Descriptor Table) — C Implementation
 * File: kernel/gdt/gdt.c
 *
 * WHY WE REDO THE GDT IN C:
 *   In Phase 2, we set up a minimal GDT in Assembly (stage2.asm).
 *   Now we rebuild it properly in C so it's:
 *     - Easier to extend (add user-mode segments, TSS later)
 *     - Part of the kernel (not just the bootloader)
 *     - Properly documented and modular
 *
 * WHAT THE GDT DOES:
 *   The GDT is an array of 8-byte "segment descriptors".
 *   Each descriptor defines a MEMORY SEGMENT:
 *     - Where it starts (base address)
 *     - How large it is (limit)
 *     - Who can use it (privilege level 0-3)
 *     - What you can do (read, write, execute)
 *
 *   We use a FLAT MEMORY MODEL — both code and data segments
 *   cover the entire 4GB address space (base=0, limit=4GB).
 *   This is the simplest and most common setup for a hobby OS.
 */

#include "gdt.h"
#include "../kernel.h"

/* ── GDT Entry Structure ───────────────────────────────────── */
/*
 * Each GDT entry is exactly 8 bytes.
 * The layout is deliberately strange (historical reasons from
 * 286 → 386 transition). We use bitfields to manage it.
 *
 * __attribute__((packed)) tells GCC: don't add padding bytes.
 * Without it, GCC might align the struct to 4-byte boundaries,
 * making it larger than 8 bytes — the CPU would misread it!
 */
typedef struct {
    uint16_t limit_low;     /* Bits 0-15 of segment limit       */
    uint16_t base_low;      /* Bits 0-15 of base address        */
    uint8_t  base_mid;      /* Bits 16-23 of base address       */
    uint8_t  access;        /* Access byte (present, DPL, type) */
    uint8_t  flags_limit;   /* High 4 bits = flags, Low 4 = limit[19:16] */
    uint8_t  base_high;     /* Bits 24-31 of base address       */
} __attribute__((packed)) gdt_entry_t;

/*
 * Access byte bits:
 *   Bit 7: Present (P)    — must be 1 for valid segment
 *   Bit 6-5: DPL          — 0=kernel ring, 3=user ring
 *   Bit 4: S              — 0=system descriptor, 1=code/data
 *   Bit 3: Executable     — 1=code segment, 0=data segment
 *   Bit 2: DC             — Direction/Conforming bit
 *   Bit 1: RW             — Readable(code)/Writable(data)
 *   Bit 0: Accessed       — CPU sets this; leave 0
 *
 * Flags nibble (high 4 bits of flags_limit):
 *   Bit 7 (G): Granularity — 0=byte limit, 1=4KB page limit
 *   Bit 6 (DB): Size       — 0=16-bit, 1=32-bit
 *   Bit 5 (L): Long mode   — 1=64-bit (we use 0)
 *   Bit 4: AVL             — Available for OS use
 */

/* Access byte constants */
#define GDT_PRESENT    0x80    /* Segment present */
#define GDT_RING0      0x00    /* Kernel privilege */
#define GDT_RING3      0x60    /* User privilege   */
#define GDT_CODE_SEG   0x18    /* S=1, Executable=1 */
#define GDT_DATA_SEG   0x10    /* S=1, Executable=0 */
#define GDT_READABLE   0x02    /* Code: readable */
#define GDT_WRITABLE   0x02    /* Data: writable */

/* Combined access bytes */
#define GDT_ACCESS_KERNEL_CODE  (GDT_PRESENT | GDT_RING0 | GDT_CODE_SEG | GDT_READABLE)
#define GDT_ACCESS_KERNEL_DATA  (GDT_PRESENT | GDT_RING0 | GDT_DATA_SEG | GDT_WRITABLE)
#define GDT_ACCESS_USER_CODE    (GDT_PRESENT | GDT_RING3 | GDT_CODE_SEG | GDT_READABLE)
#define GDT_ACCESS_USER_DATA    (GDT_PRESENT | GDT_RING3 | GDT_DATA_SEG | GDT_WRITABLE)

/* Flags: Granularity=1 (4KB), 32-bit, not long mode */
#define GDT_FLAGS_32BIT  0xCF  /* 11001111: G=1, DB=1, L=0, AVL=0, Limit[19:16]=0xF */

/* ── GDTR Structure ────────────────────────────────────────── */
/*
 * The LGDT instruction takes a pointer to this 6-byte structure.
 * It tells the CPU: "the GDT is at address X and has size Y".
 */
typedef struct {
    uint16_t size;      /* Size of GDT in bytes minus 1 */
    uint32_t address;   /* Linear address of GDT        */
} __attribute__((packed)) gdtr_t;

/* ── GDT Table ─────────────────────────────────────────────── */
#define GDT_ENTRIES 6       /* null, k-code, k-data, u-code, u-data, TSS */
static gdt_entry_t gdt[GDT_ENTRIES];
static gdtr_t gdtr;

/* ── gdt_set_gate: Set a GDT entry (public — used by tss.c) ── */
void gdt_set_gate(int index, uint32_t base, uint32_t limit,
                   uint8_t access, uint8_t flags) {
    gdt[index].base_low    = (base & 0xFFFF);
    gdt[index].base_mid    = (base >> 16) & 0xFF;
    gdt[index].base_high   = (base >> 24) & 0xFF;

    gdt[index].limit_low   = (limit & 0xFFFF);
    gdt[index].flags_limit = (flags & 0xF0) | ((limit >> 16) & 0x0F);
    gdt[index].access = access;
}

/* Local alias used within gdt_init */
#define gdt_set_entry gdt_set_gate

/* Declared in gdt.asm — loads the GDTR and reloads segment registers */
extern void gdt_flush(uint32_t gdtr_address);

/* ── gdt_init: Initialize and load the GDT ─────────────────── */
void gdt_init(void) {
    /* Entry 0: Null descriptor — required, all zeros */
    gdt_set_entry(0, 0, 0, 0, 0);

    /* Entry 1: Kernel Code — base=0, limit=4GB, ring 0, executable */
    gdt_set_entry(1, 0x00000000, 0xFFFFFFFF,
                  GDT_ACCESS_KERNEL_CODE, GDT_FLAGS_32BIT);

    /* Entry 2: Kernel Data — base=0, limit=4GB, ring 0, writable */
    gdt_set_entry(2, 0x00000000, 0xFFFFFFFF,
                  GDT_ACCESS_KERNEL_DATA, GDT_FLAGS_32BIT);

    /* Entry 3: User Code — ring 3 (user space programs) */
    gdt_set_entry(3, 0x00000000, 0xFFFFFFFF,
                  GDT_ACCESS_USER_CODE, GDT_FLAGS_32BIT);

    /* Entry 4: User Data — ring 3 */
    gdt_set_entry(4, 0x00000000, 0xFFFFFFFF,
                  GDT_ACCESS_USER_DATA, GDT_FLAGS_32BIT);

    /*
     * Entry 5: TSS descriptor — filled in by tss_init().
     * We install a placeholder null entry here so the GDT
     * is the right size when loaded. tss_init() will call
     * gdt_set_gate(5, ...) to fill in the real TSS descriptor.
     */
    gdt_set_entry(5, 0, 0, 0, 0);

    /* Set up the GDTR */
    gdtr.size    = sizeof(gdt) - 1;
    gdtr.address = (uint32_t)&gdt;

    gdt_flush((uint32_t)&gdtr);
}
