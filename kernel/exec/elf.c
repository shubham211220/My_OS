/*
 * MyOS — ELF32 Executable Loader
 * File: kernel/exec/elf.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS ELF?
 *
 * ELF = Executable and Linkable Format. The standard binary
 * format for Linux, Unix, and most non-Windows OSes.
 * When you compile a C program with GCC on Linux, the output
 * is an ELF file. We'll load ELF32 (32-bit) files.
 *
 * WHY ELF?
 *   - Well-documented, open standard
 *   - GCC produces it natively
 *   - Supports separate code/data/BSS segments
 *   - Supports dynamic linking (for later)
 *   - Our cross-compiler (i686-elf-gcc) outputs it
 *
 * ═══════════════════════════════════════════════════════════
 * ELF32 FILE STRUCTURE:
 *
 *   ┌─────────────────────────────────────────┐
 *   │ ELF Header (52 bytes)                   │ ← Offset 0
 *   │   - Magic: 0x7F 'E' 'L' 'F'            │
 *   │   - e_type: ET_EXEC (executable)        │
 *   │   - e_machine: EM_386 (x86)             │
 *   │   - e_entry: program entry point        │
 *   │   - e_phoff: offset to program headers  │
 *   │   - e_phnum: number of program headers  │
 *   ├─────────────────────────────────────────┤
 *   │ Program Headers (32 bytes each)         │ ← e_phoff
 *   │   Type PT_LOAD: "load this into memory" │
 *   │   - p_offset: offset in file            │
 *   │   - p_vaddr:  virtual address to load   │
 *   │   - p_filesz: bytes to copy from file   │
 *   │   - p_memsz:  bytes in memory (≥filesz) │
 *   │   - p_flags:  PF_R|PF_W|PF_X            │
 *   ├─────────────────────────────────────────┤
 *   │ Section Headers (optional for exec)     │
 *   ├─────────────────────────────────────────┤
 *   │ .text   (code)                          │
 *   │ .data   (initialized data)              │
 *   │ .bss    (uninitialized data — in memory)│
 *   │ .rodata (read-only data)                │
 *   └─────────────────────────────────────────┘
 *
 * ═══════════════════════════════════════════════════════════
 * LOADING STEPS:
 *
 *   1. Read the ELF header → validate magic, check ET_EXEC
 *   2. Read program headers → find all PT_LOAD segments
 *   3. For each PT_LOAD segment:
 *      a. Allocate physical pages for p_vaddr..p_vaddr+p_memsz
 *      b. Map those pages in the process's page directory
 *      c. Copy p_filesz bytes from file into memory at p_vaddr
 *      d. Zero-fill from p_filesz..p_memsz (BSS = zeros)
 *   4. Set entry point = e_entry
 *   5. Jump to entry point in Ring 3
 *
 * ═══════════════════════════════════════════════════════════
 * USER ADDRESS SPACE LAYOUT:
 *
 *   0x00000000 — 0x00000FFF  Null page (unmapped → catches null deref)
 *   0x00001000 — 0x0FFFFFFF  User code & data (loaded by ELF)
 *   0x10000000 — 0xBFFFFFFF  User heap (grows up via brk/sbrk)
 *   0xC0000000 — 0xFFFFFFFF  Kernel space (shared, Ring 0 only)
 *
 * We use a simple flat model: user programs load at their ELF
 * virtual addresses (typically starting at 0x08048000 for Linux
 * ELF, or 0x00001000 for our minimal linker script).
 */

#include "elf.h"
#include "../kernel.h"
#include "../memory/pmm.h"
#include "../memory/vmm.h"
#include "../memory/heap.h"
#include "../fs/vfs.h"

/* ── ELF32 Header — matches the ELF specification exactly ────── */
#define ELF_MAGIC   0x464C457F  /* 0x7F 'E' 'L' 'F' as uint32_t (little-endian) */

/* e_type values */
#define ET_EXEC     2   /* Executable file */

/* e_machine values */
#define EM_386      3   /* Intel 80386 */

/* Program header type */
#define PT_LOAD     1   /* Loadable segment */
#define PT_NULL     0   /* Unused segment */

/* Program header flags */
#define PF_X        0x1     /* Execute */
#define PF_W        0x2     /* Write   */
#define PF_R        0x4     /* Read    */

typedef struct {
    uint32_t e_magic;       /* 0x7F 'E' 'L' 'F'                     */
    uint8_t  e_class;       /* 1 = 32-bit, 2 = 64-bit                */
    uint8_t  e_data;        /* 1 = little-endian, 2 = big-endian     */
    uint8_t  e_version_id;  /* ELF version (always 1)                */
    uint8_t  e_os_abi;      /* Target OS ABI (0 = System V)          */
    uint8_t  e_abi_ver;
    uint8_t  e_pad[7];      /* Padding                               */
    uint16_t e_type;        /* ET_EXEC, ET_DYN, etc.                 */
    uint16_t e_machine;     /* EM_386 for x86                        */
    uint32_t e_version;     /* ELF version (always 1)                */
    uint32_t e_entry;       /* Entry point virtual address           */
    uint32_t e_phoff;       /* Offset to program header table        */
    uint32_t e_shoff;       /* Offset to section header table        */
    uint32_t e_flags;       /* Processor-specific flags              */
    uint16_t e_ehsize;      /* ELF header size (52 bytes for ELF32)  */
    uint16_t e_phentsize;   /* Size of one program header entry      */
    uint16_t e_phnum;       /* Number of program header entries      */
    uint16_t e_shentsize;   /* Size of one section header entry      */
    uint16_t e_shnum;       /* Number of section header entries      */
    uint16_t e_shstrndx;    /* Section name string table index       */
} __attribute__((packed)) elf32_header_t;

/* ── ELF32 Program Header — one per loadable segment ─────────── */
typedef struct {
    uint32_t p_type;        /* Segment type (PT_LOAD, PT_NULL, ...)  */
    uint32_t p_offset;      /* Offset of segment data in file        */
    uint32_t p_vaddr;       /* Virtual address to load segment at    */
    uint32_t p_paddr;       /* Physical address (unused for us)      */
    uint32_t p_filesz;      /* Size of segment in file               */
    uint32_t p_memsz;       /* Size of segment in memory (≥ p_filesz)*/
    uint32_t p_flags;       /* Segment flags: PF_R, PF_W, PF_X      */
    uint32_t p_align;       /* Alignment (usually page-aligned)      */
} __attribute__((packed)) elf32_phdr_t;

/* ── align_up: Round address up to page boundary ────────────── */
static inline uint32_t align_up(uint32_t addr, uint32_t align) {
    return (addr + align - 1) & ~(align - 1);
}

/* ── elf_validate: Check ELF magic and type ─────────────────── */
static bool elf_validate(const elf32_header_t* hdr) {
    if (hdr->e_magic != ELF_MAGIC) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("Bad magic number\n");
        return false;
    }
    if (hdr->e_class != 1) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("Not ELF32\n");
        return false;
    }
    if (hdr->e_type != ET_EXEC) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("Not an executable (ET_EXEC)\n");
        return false;
    }
    if (hdr->e_machine != EM_386) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("Not x86 (EM_386)\n");
        return false;
    }
    return true;
}

/* ── elf_load: Load an ELF binary from VFS into a new address space */
/*
 * path:       VFS path to the ELF file (e.g., "/bin/hello")
 * page_dir:   Output — the new process's page directory
 * entry_out:  Output — the ELF entry point address
 *
 * Returns true on success.
 *
 * MEMORY OWNERSHIP:
 *   The caller is responsible for freeing the page directory
 *   when the process exits (via vmm_destroy_address_space).
 */
bool elf_load(const char* path, uint32_t** page_dir_out, uint32_t* entry_out) {
    /* ── Step 1: Open the file ───────────────────────────────── */
    int fd = vfs_open(path, O_READ);
    if (fd < 0) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("File not found: ");
        vga_puts(path);
        vga_putchar('\n');
        return false;
    }

    /* ── Step 2: Read and validate the ELF header ────────────── */
    elf32_header_t hdr;
    int32_t n = vfs_read(fd, &hdr, sizeof(hdr));
    if (n < (int32_t)sizeof(hdr)) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("File too small for ELF header\n");
        vfs_close(fd);
        return false;
    }

    if (!elf_validate(&hdr)) {
        vfs_close(fd);
        return false;
    }

    vga_puts_color("  [ELF] ", VGA_CYAN);
    vga_puts("Loading '");
    vga_puts(path);
    vga_puts("' entry=");
    vga_put_hex(hdr.e_entry);
    vga_puts(" segments=");
    vga_put_int(hdr.e_phnum);
    vga_putchar('\n');

    /* ── Step 3: Create a new page directory for this process ── */
    /*
     * vmm_create_address_space() allocates a new page directory
     * and copies the kernel's page directory entries (upper half).
     * This means the kernel is always accessible from Ring 0,
     * even when running in a user process's address space.
     */
    uint32_t* page_dir = vmm_create_address_space();
    if (!page_dir) {
        vga_puts_color("  [ELF] ", VGA_LRED);
        vga_puts("Out of memory for page directory\n");
        vfs_close(fd);
        return false;
    }

    /* ── Step 4: Read and process each program header ─────────── */
    elf32_phdr_t* phdrs = (elf32_phdr_t*)kmalloc(hdr.e_phnum * sizeof(elf32_phdr_t));
    if (!phdrs) {
        vfs_close(fd);
        return false;
    }

    /* Seek to program header table and read all headers */
    vfs_seek(fd, hdr.e_phoff);
    vfs_read(fd, phdrs, hdr.e_phnum * sizeof(elf32_phdr_t));

    uint8_t* load_buf = (uint8_t*)kmalloc(PAGE_SIZE);
    if (!load_buf) { kfree(phdrs); vfs_close(fd); return false; }

    for (uint16_t i = 0; i < hdr.e_phnum; i++) {
        elf32_phdr_t* ph = &phdrs[i];

        if (ph->p_type != PT_LOAD) continue;   /* Skip non-loadable segments */
        if (ph->p_memsz == 0) continue;

        vga_puts("         LOAD vaddr="); vga_put_hex(ph->p_vaddr);
        vga_puts(" filesz="); vga_put_int(ph->p_filesz);
        vga_puts(" memsz=");  vga_put_int(ph->p_memsz);
        vga_putchar('\n');

        /* ── Allocate physical pages for this segment ──────────
         *
         * We need ceil(p_memsz / PAGE_SIZE) pages.
         * Map them into the new address space at p_vaddr.
         *
         * Page flags:
         *   PF_W set → PAGE_WRITE (writable)
         *   PF_X set → no special flag in our simple paging
         *   All user segments → PAGE_USER
         */
        uint32_t vaddr_start = ph->p_vaddr & ~(PAGE_SIZE - 1);
        uint32_t vaddr_end   = align_up(ph->p_vaddr + ph->p_memsz, PAGE_SIZE);
        uint32_t page_flags  = PAGE_PRESENT | PAGE_USER;
        if (ph->p_flags & PF_W) page_flags |= PAGE_WRITE;

        for (uint32_t va = vaddr_start; va < vaddr_end; va += PAGE_SIZE) {
            uint32_t phys = pmm_alloc_page();
            if (!phys) {
                vga_puts_color("  [ELF] ", VGA_LRED);
                vga_puts("Out of physical memory!\n");
                goto fail;
            }
            /* Zero the newly allocated page */
            uint8_t* page_ptr = (uint8_t*)phys;
            for (uint32_t b = 0; b < PAGE_SIZE; b++) page_ptr[b] = 0;

            /* Map virtual address → physical page in this process's page dir */
            vmm_map_page(page_dir, va, phys, page_flags);
        }

        /* ── Copy file data into the mapped pages ──────────────
         *
         * We read from the file in PAGE_SIZE chunks and copy
         * to the virtual addresses. Since we're in the kernel
         * with identity mapping + the new mappings, we can
         * write directly to the physical addresses.
         *
         * IMPORTANT: We write to PHYSICAL addresses (since paging
         * maps kernel virtual == physical). We compute phys from
         * vmm_map_page's effect on the page tables.
         *
         * For simplicity: since we identity-map kernel memory,
         * and the new user pages are also in our PMM range
         * which is identity-mapped, we can just write to p_vaddr directly
         * IF we switch to the new page directory first.
         *
         * BETTER APPROACH: switch to new page dir, write, switch back.
         */
        vmm_switch_page_dir(page_dir);

        vfs_seek(fd, ph->p_offset);
        uint32_t remaining = ph->p_filesz;
        uint32_t dest      = ph->p_vaddr;

        while (remaining > 0) {
            uint32_t chunk = (remaining < PAGE_SIZE) ? remaining : PAGE_SIZE;
            vfs_read(fd, load_buf, chunk);
            uint8_t* dp = (uint8_t*)dest;
            for (uint32_t b = 0; b < chunk; b++) dp[b] = load_buf[b];
            dest      += chunk;
            remaining -= chunk;
        }

        /* Zero BSS: from p_filesz to p_memsz */
        uint8_t* bss_start = (uint8_t*)(ph->p_vaddr + ph->p_filesz);
        uint32_t bss_size  = ph->p_memsz - ph->p_filesz;
        for (uint32_t b = 0; b < bss_size; b++) bss_start[b] = 0;

        /* Switch back to kernel page directory */
        vmm_switch_page_dir(vmm_get_kernel_dir());
    }

    kfree(load_buf);
    kfree(phdrs);
    vfs_close(fd);

    *page_dir_out = page_dir;
    *entry_out    = hdr.e_entry;

    vga_puts_color("  [ELF] ", VGA_LGREEN);
    vga_puts("Loaded successfully, entry=");
    vga_put_hex(hdr.e_entry);
    vga_putchar('\n');
    return true;

fail:
    kfree(load_buf);
    kfree(phdrs);
    vfs_close(fd);
    return false;
}
