/*
 * MyOS — Kernel Heap Allocator
 * File: kernel/memory/heap.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS THE HEAP?
 *
 * The heap is a region of memory used for DYNAMIC ALLOCATION.
 * When the kernel needs memory at runtime (size unknown at compile
 * time), it calls kmalloc(). When done, it calls kfree().
 *
 * Without a heap:
 *   - All kernel data must be known at compile time
 *   - Can't create dynamic structures (linked lists, trees, etc.)
 *   - Can't support variable numbers of processes, files, etc.
 *
 * ═══════════════════════════════════════════════════════════
 * HOW WE IMPLEMENT IT: THE BLOCK HEADER APPROACH
 *
 * We manage a contiguous region of memory (our heap region).
 * We divide it into BLOCKS. Each block has a small HEADER
 * followed by the usable data area.
 *
 *   HEAP MEMORY:
 *   ┌────────────┬─────────────────┬────────────┬────────────────┐
 *   │  Header 1  │   Data Block 1  │  Header 2  │  Data Block 2  │
 *   │ (12 bytes) │  (user memory)  │ (12 bytes) │  (user memory) │
 *   └────────────┴─────────────────┴────────────┴────────────────┘
 *
 * HEADER STRUCTURE:
 *   - size:    how large the data block is (not including header)
 *   - is_free: 1 if this block is available, 0 if allocated
 *   - next:    pointer to the next header (linked list)
 *
 * ALLOCATION (kmalloc):
 *   1. Walk the linked list of blocks
 *   2. Find a FREE block of sufficient size
 *   3. If exact fit or can't split: just mark it used, return data ptr
 *   4. If large enough to split: split into [allocated][new free block]
 *   5. If no free block: expand heap (allocate more pages from PMM)
 *
 * FREEING (kfree):
 *   1. Find the header (ptr - sizeof(header))
 *   2. Mark is_free = 1
 *   3. COALESCE: merge adjacent free blocks to prevent fragmentation
 *
 * ═══════════════════════════════════════════════════════════
 * FRAGMENTATION
 *
 * If you allocate and free many different-sized blocks, you can end
 * up with lots of small free blocks that can't satisfy a large request.
 * This is FRAGMENTATION.
 *
 * Our coalescing step merges adjacent free blocks to reduce this.
 *
 * Example (fragmentation):
 *   [USED 8KB][FREE 4KB][USED 16KB][FREE 4KB]
 *   → Can't satisfy a 6KB request even though 8KB total is free!
 *
 * After better allocation (coalescing adjacent frees, different heap design):
 *   [FREE 8KB] (coalesced) → can satisfy 6KB ✓
 *
 * ═══════════════════════════════════════════════════════════
 * OUR HEAP LOCATION:
 *   We place the heap starting at 0x200000 (2MB mark).
 *   It can grow up to 0x400000 (4MB) = 2MB of heap space.
 *   We'll expand with PMM pages as needed.
 */

#include "heap.h"
#include "pmm.h"
#include "../kernel.h"

/* ── Heap boundaries ────────────────────────────────────────── */
#define HEAP_START      0x200000    /* 2MB — where heap begins */
#define HEAP_MAX        0x400000    /* 4MB — maximum heap end  */
#define HEAP_INITIAL    0x10000     /* 64KB initially allocated */
#define MIN_SPLIT_SIZE  16          /* Don't split blocks smaller than this */

/* ── Block header structure ─────────────────────────────────── */
typedef struct block_header {
    uint32_t             size;      /* Size of DATA area (not header) */
    uint32_t             is_free;   /* 1 = free, 0 = allocated         */
    struct block_header* next;      /* Pointer to next block's header   */
} block_header_t;

#define HEADER_SIZE  sizeof(block_header_t)   /* 12 bytes on 32-bit */

/* ── Heap state ─────────────────────────────────────────────── */
static block_header_t* heap_start_ptr = NULL;   /* First block in list */
static uint32_t        heap_current_end = 0;     /* Current heap end    */

/* ── expand_heap: Grow heap by allocating more pages ────────── */
static bool expand_heap(uint32_t min_size) {
    /* Round up to page boundary */
    uint32_t pages_needed = (min_size + PAGE_SIZE - 1) / PAGE_SIZE;
    uint32_t bytes_needed = pages_needed * PAGE_SIZE;

    if (heap_current_end + bytes_needed > HEAP_MAX) {
        return false;   /* Would exceed max heap size */
    }

    /* Allocate physical pages and identity-map them to the same address */
    for (uint32_t i = 0; i < pages_needed; i++) {
        uint32_t phys = pmm_alloc_page();
        if (!phys) return false;
        /* For now, physical == virtual (identity mapped by VMM) */
    }

    /* Create a new free block in the expanded area */
    block_header_t* new_block = (block_header_t*)heap_current_end;
    new_block->size    = bytes_needed - HEADER_SIZE;
    new_block->is_free = 1;
    new_block->next    = NULL;

    heap_current_end += bytes_needed;

    /* Attach to end of linked list */
    block_header_t* curr = heap_start_ptr;
    while (curr->next) curr = curr->next;
    curr->next = new_block;

    return true;
}

/* ── heap_init: Initialize the kernel heap ──────────────────── */
void heap_init(void) {
    heap_start_ptr   = (block_header_t*)HEAP_START;
    heap_current_end = HEAP_START + HEAP_INITIAL;

    /*
     * Create one large free block covering the initial heap.
     * The first block's data area = HEAP_INITIAL - HEADER_SIZE bytes.
     */
    heap_start_ptr->size    = HEAP_INITIAL - HEADER_SIZE;
    heap_start_ptr->is_free = 1;
    heap_start_ptr->next    = NULL;

    vga_puts_color("  [HEAP] ", VGA_CYAN);
    vga_puts("Kernel heap initialized @ 0x");
    vga_put_hex(HEAP_START);
    vga_puts(" (");
    vga_put_int(HEAP_INITIAL / 1024);
    vga_puts(" KB initial)\n");
}

/* ── kmalloc: Allocate `size` bytes from the kernel heap ────── */
/*
 * FIRST-FIT ALGORITHM:
 *   Walk blocks and take the first one that's big enough.
 *   Simple but fast. "Best-fit" reduces fragmentation but is slower.
 *
 * SPLITTING:
 *   If a block is much larger than needed, we split it:
 *   Before: [FREE 100 bytes]
 *   After:  [USED 32 bytes | header | FREE 56 bytes]
 *   This avoids wasting the leftover space.
 */
void* kmalloc(uint32_t size) {
    if (size == 0) return NULL;

    /* Align size to 4 bytes (32-bit alignment for performance) */
    size = (size + 3) & ~3;

    block_header_t* curr = heap_start_ptr;

    while (curr) {
        if (curr->is_free && curr->size >= size) {

            /* Try to split the block if there's enough leftover */
            if (curr->size >= size + HEADER_SIZE + MIN_SPLIT_SIZE) {
                /*
                 * The split point:
                 *   Current data area starts at: curr + HEADER_SIZE
                 *   New block header starts at:  curr + HEADER_SIZE + size
                 */
                block_header_t* new_block = (block_header_t*)(
                    (uint8_t*)curr + HEADER_SIZE + size
                );
                new_block->size    = curr->size - size - HEADER_SIZE;
                new_block->is_free = 1;
                new_block->next    = curr->next;

                curr->size = size;
                curr->next = new_block;
            }

            curr->is_free = 0;  /* Mark as allocated */

            /* Return pointer to the DATA area (after the header) */
            return (void*)((uint8_t*)curr + HEADER_SIZE);
        }
        curr = curr->next;
    }

    /* No suitable block found — try to expand the heap */
    if (expand_heap(size + HEADER_SIZE)) {
        return kmalloc(size);   /* Retry after expansion */
    }

    return NULL;    /* Out of kernel heap memory */
}

/* ── kfree: Release memory back to the heap ────────────────── */
/*
 * COALESCING:
 *   After marking a block free, we merge it with adjacent free blocks.
 *   Without coalescing, many small free blocks build up and we can't
 *   satisfy large allocations even with plenty of total free space.
 */
void kfree(void* ptr) {
    if (!ptr) return;

    /* Get the header — it's right before the data pointer */
    block_header_t* block = (block_header_t*)((uint8_t*)ptr - HEADER_SIZE);
    block->is_free = 1;

    /* ── Coalesce: merge adjacent free blocks ────────────── */
    /*
     * Walk from the beginning and merge consecutive free blocks.
     * We can only merge with the NEXT block (singly linked list).
     */
    block_header_t* curr = heap_start_ptr;
    while (curr && curr->next) {
        if (curr->is_free && curr->next->is_free) {
            /* Merge: absorb next block's size + its header */
            curr->size += HEADER_SIZE + curr->next->size;
            curr->next  = curr->next->next;
            /* Don't advance — check again in case next is also free */
        } else {
            curr = curr->next;
        }
    }
}

/* ── kcalloc: Allocate and zero-initialize ──────────────────── */
void* kcalloc(uint32_t count, uint32_t size) {
    uint32_t total = count * size;
    void* ptr = kmalloc(total);
    if (ptr) {
        uint8_t* p = (uint8_t*)ptr;
        for (uint32_t i = 0; i < total; i++) p[i] = 0;
    }
    return ptr;
}

/* ── krealloc: Resize an existing allocation ────────────────── */
void* krealloc(void* ptr, uint32_t new_size) {
    if (!ptr) return kmalloc(new_size);
    if (!new_size) { kfree(ptr); return NULL; }

    block_header_t* block = (block_header_t*)((uint8_t*)ptr - HEADER_SIZE);

    if (block->size >= new_size) return ptr;    /* Already big enough */

    /* Allocate new, copy old data, free old */
    void* new_ptr = kmalloc(new_size);
    if (!new_ptr) return NULL;

    uint8_t* src = (uint8_t*)ptr;
    uint8_t* dst = (uint8_t*)new_ptr;
    for (uint32_t i = 0; i < block->size; i++) dst[i] = src[i];

    kfree(ptr);
    return new_ptr;
}

/* ── heap_dump: Debug — print heap block list ───────────────── */
void heap_dump(void) {
    vga_puts_color("\n  === Heap Dump ===\n", VGA_YELLOW);
    block_header_t* curr = heap_start_ptr;
    int i = 0;
    uint32_t total_free = 0, total_used = 0;

    while (curr) {
        vga_puts("  Block ");
        vga_put_int(i++);
        vga_puts(" @ "); vga_put_hex((uint32_t)curr);
        vga_puts(" size="); vga_put_int(curr->size);
        if (curr->is_free) {
            vga_puts_color("  FREE\n", VGA_LGREEN);
            total_free += curr->size;
        } else {
            vga_puts_color("  USED\n", VGA_LRED);
            total_used += curr->size;
        }
        curr = curr->next;
    }

    vga_puts("  Total free: "); vga_put_int(total_free); vga_puts(" bytes\n");
    vga_puts("  Total used: "); vga_put_int(total_used); vga_puts(" bytes\n");
}
