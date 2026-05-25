/*
 * MyOS — Virtual Memory Manager (VMM) — Paging
 * File: kernel/memory/vmm.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHY VIRTUAL MEMORY?
 *
 * Without virtual memory, every program sees the SAME physical
 * addresses. Problems:
 *   - Program A at address 0x400000, Program B also at 0x400000 → crash
 *   - A buggy program can overwrite the kernel → system crash
 *   - Programs need to be loaded at specific addresses
 *
 * With virtual memory (paging):
 *   - Each process gets its OWN private address space (0 to 4GB)
 *   - Two processes can both use address 0x400000 — they map to
 *     DIFFERENT physical pages (transparent to the programs)
 *   - Kernel pages are marked "supervisor only" — user programs
 *     trying to access them get a Page Fault (#14)
 *   - Programs don't need to know physical addresses
 *
 * ═══════════════════════════════════════════════════════════
 * HOW PAGING WORKS ON x86
 *
 * When paging is enabled, every memory access goes through the
 * CPU's Memory Management Unit (MMU):
 *
 *   Virtual Address → [Page Directory] → [Page Table] → Physical Address
 *
 * TWO-LEVEL PAGE TABLE STRUCTURE:
 *
 *   32-bit virtual address is split into 3 fields:
 *   ┌──────────┬──────────┬────────────┐
 *   │ DIR[9:0] │ TBL[9:0] │ OFFSET[11:0]│
 *   │ 10 bits  │ 10 bits  │  12 bits    │
 *   └──────────┴──────────┴────────────┘
 *    Bits 31-22  Bits 21-12  Bits 11-0
 *
 *   DIR bits    → index into Page Directory (1024 entries)
 *   TBL bits    → index into Page Table (1024 entries)
 *   OFFSET bits → byte offset within the 4KB page
 *
 *   PAGE DIRECTORY: 1 per process, 1024 entries × 4 bytes = 4KB
 *   PAGE TABLE:     Up to 1024 per process, 1024 entries × 4 bytes = 4KB each
 *
 *   Total page tables if all 4GB mapped: 1024 × 4KB = 4MB
 *   (This is why we use 2 levels — we only allocate tables we need!)
 *
 * PAGE DIRECTORY ENTRY (PDE) — 32 bits:
 *   Bit 0: Present   — 1 if this entry is valid
 *   Bit 1: R/W       — 0=read-only, 1=read-write
 *   Bit 2: U/S       — 0=supervisor only, 1=user accessible
 *   Bit 3: PWT       — Page Write-Through caching
 *   Bit 4: PCD       — Page Cache Disable
 *   Bit 5: Accessed  — CPU sets this on first access
 *   Bit 6: Reserved (0)
 *   Bit 7: PS        — Page size (0=4KB, 1=4MB)
 *   Bits 8-11: Ignored
 *   Bits 12-31: Physical address of Page Table >> 12
 *
 * PAGE TABLE ENTRY (PTE) — 32 bits:
 *   Bit 0: Present
 *   Bit 1: R/W
 *   Bit 2: U/S
 *   Bits 3-6: Caching flags
 *   Bit 5: Accessed
 *   Bit 6: Dirty     — CPU sets this on write
 *   Bits 12-31: Physical address of page >> 12
 *
 * CR3 REGISTER:
 *   The CPU knows where the Page Directory is from CR3.
 *   Loading CR3 switches the active page directory (used for task switching).
 *   The top 20 bits of CR3 = physical address of page directory >> 12.
 *
 * ENABLING PAGING:
 *   1. Create a page directory
 *   2. Map kernel pages (identity map: virt == phys for now)
 *   3. Load CR3 with page directory address
 *   4. Set CR0 bit 31 (PG = Paging Enable)
 *
 * ═══════════════════════════════════════════════════════════
 * IDENTITY MAPPING (for now)
 *
 * The simplest approach: map virtual address X to physical address X.
 * This means our kernel code doesn't need to change — it was written
 * assuming physical addresses, and virtual addresses are the same.
 *
 * Later (when we add user processes), we'll create separate page
 * directories where user virtual addresses map to different physical pages.
 */

#include "vmm.h"
#include "pmm.h"
#include "../kernel.h"

/* ── Page directory and tables for kernel ───────────────────── */
/*
 * __attribute__((aligned(4096))) ensures these are 4KB-aligned.
 * The CPU requires page directories and tables to be page-aligned!
 * If not aligned, the bottom 12 bits of CR3 would be wrong.
 */

/* The kernel page directory — one per address space */
static uint32_t kernel_page_dir[1024] __attribute__((aligned(PAGE_SIZE)));

/* Page tables for the first 8MB (2 × 1024 entries × 4KB per page) */
/* We need at least enough to identity-map the kernel */
static uint32_t kernel_page_tables[2][1024] __attribute__((aligned(PAGE_SIZE)));

/* ── Page flag constants ─────────────────────────────────────── */
#define PAGE_PRESENT    0x01    /* Page is in memory           */
#define PAGE_WRITE      0x02    /* Page is writable            */
#define PAGE_USER       0x04    /* Accessible from ring 3      */
#define PAGE_ACCESSED   0x20    /* CPU sets when accessed      */
#define PAGE_DIRTY      0x40    /* CPU sets when written       */

/* Common combinations */
#define PAGE_KERNEL_RW  (PAGE_PRESENT | PAGE_WRITE)
#define PAGE_USER_RW    (PAGE_PRESENT | PAGE_WRITE | PAGE_USER)

/* ── vmm_map_page: Map a virtual address to a physical page ─── */
void vmm_map_page(uint32_t* page_dir, uint32_t virt, uint32_t phys, uint32_t flags) {
    uint32_t dir_idx = virt >> 22;          /* Top 10 bits */
    uint32_t tbl_idx = (virt >> 12) & 0x3FF; /* Middle 10 bits */

    /* Check if the page table for this directory entry exists */
    if (!(page_dir[dir_idx] & PAGE_PRESENT)) {
        /*
         * No page table yet — allocate a new physical page for it.
         * The page table itself must live in physical memory.
         */
        uint32_t new_table = pmm_alloc_page();
        if (!new_table) return;  /* Out of memory */

        /* Zero out the new page table */
        uint32_t* tbl = (uint32_t*)new_table;
        for (int i = 0; i < 1024; i++) tbl[i] = 0;

        /* Install in page directory */
        page_dir[dir_idx] = new_table | PAGE_KERNEL_RW;
    }

    /* Get pointer to the page table */
    uint32_t* page_table = (uint32_t*)(page_dir[dir_idx] & ~0xFFF);

    /* Set the page table entry */
    page_table[tbl_idx] = (phys & ~0xFFF) | (flags & 0xFFF);
}

/* ── vmm_unmap_page: Remove a virtual address mapping ──────── */
void vmm_unmap_page(uint32_t* page_dir, uint32_t virt) {
    uint32_t dir_idx = virt >> 22;
    uint32_t tbl_idx = (virt >> 12) & 0x3FF;

    if (!(page_dir[dir_idx] & PAGE_PRESENT)) return;

    uint32_t* page_table = (uint32_t*)(page_dir[dir_idx] & ~0xFFF);
    page_table[tbl_idx] = 0;   /* Clear the entry */

    /* Invalidate the TLB entry for this virtual address */
    /* TLB = Translation Lookaside Buffer (CPU's page table cache) */
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

/* ── vmm_init: Set up kernel paging and enable it ──────────── */
void vmm_init(void) {
    /* Clear the page directory */
    for (int i = 0; i < 1024; i++) kernel_page_dir[i] = 0;

    /*
     * IDENTITY MAP the first 8MB of RAM.
     *
     * We map virtual 0x00000000–0x007FFFFF to physical 0x00000000–0x007FFFFF.
     * This covers:
     *   - BIOS data, IVT (low memory)
     *   - VGA buffer (0xB8000) — wait, this is above 8MB?
     *
     * No — 0xB8000 = 753664 decimal ≈ 736KB. It's within the first 1MB.
     * 8MB = 0x800000 = 8,388,608 bytes. VGA is at 0xB8000 < 0x800000. ✓
     *
     * We use 2 page tables:
     *   Table 0 covers 0x000000–0x3FFFFF (first 4MB)
     *   Table 1 covers 0x400000–0x7FFFFF (second 4MB)
     */
    for (int t = 0; t < 2; t++) {
        for (int i = 0; i < 1024; i++) {
            uint32_t phys_addr = (t * 1024 + i) * PAGE_SIZE;
            /*
             * Mark as Present + Writable.
             * We use PAGE_WRITE for all — we'll fine-tune permissions later.
             * Note: VGA memory (0xA0000–0xBFFFF) is mapped here too.
             */
            kernel_page_tables[t][i] = phys_addr | PAGE_KERNEL_RW;
        }

        /* Install page table in the page directory */
        kernel_page_dir[t] = (uint32_t)kernel_page_tables[t] | PAGE_KERNEL_RW;
    }

    /*
     * Load CR3 with the address of our page directory.
     * The CPU uses CR3 to find the active page directory.
     *
     * Then set CR0 bit 31 (PG flag) to ENABLE PAGING.
     *
     * AFTER this instruction, EVERY memory access goes through the MMU!
     * Since we identity-mapped everything, our code keeps running normally.
     */
    __asm__ volatile (
        "mov %0, %%cr3\n"       /* Load page directory address into CR3 */
        "mov %%cr0, %%eax\n"    /* Read CR0                             */
        "or $0x80000000, %%eax\n" /* Set bit 31 (PG = Paging Enable)   */
        "mov %%eax, %%cr0\n"    /* Write back — PAGING IS NOW ON!      */
        :
        : "r"(kernel_page_dir)
        : "eax"
    );

    vga_puts_color("  [VMM] ", VGA_CYAN);
    vga_puts("Paging enabled — identity-mapped 8MB\n");
}

/* ── vmm_get_kernel_dir: Return kernel page directory ──────── */
uint32_t* vmm_get_kernel_dir(void) {
    return kernel_page_dir;
}

/* ── vmm_create_address_space: Allocate new page directory ─── */
/*
 * Creates a fresh page directory for a new process.
 * Copies kernel page directory entries so the kernel is
 * always visible from every process (needed for syscalls).
 */
uint32_t* vmm_create_address_space(void) {
    uint32_t phys = pmm_alloc_page();
    if (!phys) return NULL;

    uint32_t* dir = (uint32_t*)phys;

    /* Copy kernel mappings (upper half or all for now) */
    for (int i = 0; i < 1024; i++) {
        dir[i] = kernel_page_dir[i];
    }

    return dir;
}

/* ── vmm_switch_page_dir: Switch to a different address space ─ */
void vmm_switch_page_dir(uint32_t* dir) {
    __asm__ volatile ("mov %0, %%cr3" : : "r"(dir) : "memory");
}
