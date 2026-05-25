/*
 * MyOS — Physical Memory Manager (PMM)
 * File: kernel/memory/pmm.c
 *
 * ═══════════════════════════════════════════════════════════
 * THE MEMORY PROBLEM
 *
 * Right now our kernel just uses whatever memory it wants.
 * That works when we're alone, but once we have:
 *   - Multiple processes
 *   - Dynamic allocation (malloc)
 *   - Drivers allocating buffers
 *   - The kernel heap
 *
 * ...we need to TRACK which RAM is free and which is used.
 * Without tracking, two things could use the same RAM → corruption.
 *
 * ═══════════════════════════════════════════════════════════
 * HOW MEMORY IS DIVIDED: PAGES
 *
 * Instead of tracking every byte, we divide RAM into fixed-size
 * chunks called PAGES. On x86, each page = 4096 bytes (4 KB).
 *
 * WHY 4KB?
 *   - Hardware page tables work in 4KB units
 *   - Small enough to avoid waste, large enough to be efficient
 *   - 4GB RAM / 4KB page = 1,048,576 pages (1M pages)
 *
 *   RAM:    [PAGE 0][PAGE 1][PAGE 2]...[PAGE N]
 *            0       4KB     8KB          ...
 *
 * ═══════════════════════════════════════════════════════════
 * THE BITMAP ALLOCATOR
 *
 * We track page usage with a BITMAP — one bit per page:
 *   bit = 0 → page is FREE
 *   bit = 1 → page is USED
 *
 * For 32MB of RAM:
 *   32MB / 4KB = 8192 pages
 *   8192 bits / 8 = 1024 bytes = 1KB bitmap
 *
 * To allocate a page:
 *   1. Scan bitmap for a 0 bit
 *   2. Set it to 1 (mark used)
 *   3. Return address = bit_index × 4096
 *
 * To free a page:
 *   1. bit_index = address / 4096
 *   2. Set that bit to 0
 *
 * Time complexity: O(n) worst case for allocation, O(1) for free.
 * Space overhead: 1 bit per 32KB of RAM (negligible).
 *
 * ═══════════════════════════════════════════════════════════
 * MEMORY MAP FROM BIOS (E820)
 *
 * Not all RAM is available to us. The BIOS provides a memory map
 * telling us which regions are:
 *   Type 1: Usable RAM         ← we can use this
 *   Type 2: Reserved           ← hands off (BIOS, APIC, etc.)
 *   Type 3: ACPI Reclaimable
 *   Type 4: ACPI NVS
 *   Type 5: Bad memory
 *
 * For now, we'll hardcode our available region (0x100000–end).
 * In a production OS, stage2 would query E820 and pass the map
 * to the kernel via a structure in a known memory location.
 *
 * ═══════════════════════════════════════════════════════════
 * MEMORY LAYOUT WE'LL USE:
 *
 *   0x000000 – 0x0FFFFF  → Reserved (BIOS, VGA, bootloader)
 *   0x100000 – 0x10FFFF  → Kernel code + data (loaded by stage2)
 *   0x110000 – 0x17FFFF  → Kernel heap (grows upward)
 *   0x180000 – end       → Free pages (managed by PMM)
 *
 * Physical address of kernel end is exported by linker.ld.
 */

#include "pmm.h"
#include "../kernel.h"

/* ── Page size constant ─────────────────────────────────────── */
#define PAGE_SIZE   4096        /* 4KB pages */
#define PAGES_MAX   (256 * 1024)/* Support up to 1GB RAM (256K pages) */

/* ── Bitmap storage ─────────────────────────────────────────── */
/*
 * Each uint32_t holds 32 bits (32 pages).
 * PAGES_MAX / 32 = total uint32_t entries in bitmap.
 */
static uint32_t bitmap[PAGES_MAX / 32];

/* Total pages and free page count */
static uint32_t total_pages = 0;
static uint32_t free_pages  = 0;

/* ── Bitmap helper macros ───────────────────────────────────── */
/*
 * page N → stored in bitmap[N/32], bit (N%32)
 *
 * Example: page 65 → bitmap[65/32] = bitmap[2], bit 65%32 = bit 1
 */
#define BIT_INDEX(page)   ((page) / 32)      /* Which uint32_t */
#define BIT_OFFSET(page)  ((page) % 32)      /* Which bit within it */

#define PMM_SET(page)   (bitmap[BIT_INDEX(page)] |=  (1 << BIT_OFFSET(page)))
#define PMM_CLEAR(page) (bitmap[BIT_INDEX(page)] &= ~(1 << BIT_OFFSET(page)))
#define PMM_TEST(page)  (bitmap[BIT_INDEX(page)] &   (1 << BIT_OFFSET(page)))

/* ── addr_to_page / page_to_addr helpers ───────────────────── */
static inline uint32_t addr_to_page(uint32_t addr) { return addr / PAGE_SIZE; }
static inline uint32_t page_to_addr(uint32_t page) { return page * PAGE_SIZE; }

/* ── pmm_init: Initialize the physical memory manager ──────── */
/*
 * Parameters:
 *   mem_start: first address we're allowed to manage (page-aligned)
 *   mem_end:   last address (exclusive) of available RAM
 *
 * Everything below mem_start is marked USED (kernel, bootloader, etc.)
 * Everything between mem_start and mem_end starts as FREE.
 */
void pmm_init(uint32_t mem_start, uint32_t mem_end) {
    /* Mark ALL pages as used initially (safe default) */
    uint32_t bitmap_bytes = sizeof(bitmap);
    for (uint32_t i = 0; i < bitmap_bytes / 4; i++) bitmap[i] = 0xFFFFFFFF;

    total_pages = mem_end / PAGE_SIZE;
    free_pages  = 0;

    /* Free pages from mem_start to mem_end */
    uint32_t start_page = addr_to_page(mem_start);
    uint32_t end_page   = addr_to_page(mem_end);

    for (uint32_t p = start_page; p < end_page; p++) {
        PMM_CLEAR(p);   /* Mark as free */
        free_pages++;
    }

    vga_puts_color("  [PMM] ", VGA_CYAN);
    vga_puts("Physical Memory Manager initialized\n");
    vga_puts("        Free pages: ");
    vga_put_int(free_pages);
    vga_puts(" (");
    vga_put_int(free_pages * 4);
    vga_puts(" KB)\n");
}

/* ── pmm_alloc_page: Allocate one free page ────────────────── */
/*
 * Returns the physical address of the allocated page.
 * Returns 0 if no free pages (out of memory).
 *
 * ALGORITHM:
 *   We scan the bitmap 32 bits at a time (fast path).
 *   If a uint32_t == 0xFFFFFFFF, all 32 pages are used → skip.
 *   Otherwise, find the first 0 bit within it.
 */
uint32_t pmm_alloc_page(void) {
    for (uint32_t i = 0; i < PAGES_MAX / 32; i++) {
        if (bitmap[i] == 0xFFFFFFFF) continue;  /* All 32 pages used */

        /* Find the first free bit (first 0 bit) */
        for (uint32_t bit = 0; bit < 32; bit++) {
            uint32_t page = i * 32 + bit;
            if (!PMM_TEST(page)) {
                PMM_SET(page);  /* Mark as used */
                free_pages--;
                return page_to_addr(page);
            }
        }
    }
    return 0;   /* Out of memory! */
}

/* ── pmm_free_page: Free a previously allocated page ───────── */
void pmm_free_page(uint32_t addr) {
    uint32_t page = addr_to_page(addr);
    if (PMM_TEST(page)) {   /* Only free if it's actually used */
        PMM_CLEAR(page);
        free_pages++;
    }
}

/* ── pmm_alloc_pages: Allocate N contiguous pages ──────────── */
/*
 * Needed for things like DMA buffers or large allocations.
 * More complex: must find N consecutive free pages.
 */
uint32_t pmm_alloc_pages(uint32_t count) {
    if (count == 1) return pmm_alloc_page();

    uint32_t run_start = 0;
    uint32_t run_len   = 0;

    for (uint32_t p = 0; p < total_pages; p++) {
        if (!PMM_TEST(p)) {
            if (run_len == 0) run_start = p;
            run_len++;
            if (run_len == count) {
                /* Found enough consecutive pages — mark all used */
                for (uint32_t i = run_start; i < run_start + count; i++) {
                    PMM_SET(i);
                    free_pages--;
                }
                return page_to_addr(run_start);
            }
        } else {
            run_len = 0;    /* Reset run — this page is used */
        }
    }
    return 0;   /* Not enough contiguous pages */
}

/* ── pmm_free_pages: Free N contiguous pages ───────────────── */
void pmm_free_pages(uint32_t addr, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        pmm_free_page(addr + i * PAGE_SIZE);
    }
}

/* ── pmm_get_free_pages: Query free page count ─────────────── */
uint32_t pmm_get_free_pages(void) { return free_pages; }
uint32_t pmm_get_total_pages(void) { return total_pages; }
