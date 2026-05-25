/*
 * MyOS — exec() Implementation
 * File: kernel/exec/exec.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT exec() DOES:
 *
 * exec() replaces the current process with a new program.
 * Steps:
 *   1. Load the ELF binary (via elf_load)
 *   2. Set up a new user stack
 *   3. Place argc, argv, envp on the user stack
 *   4. Update the current process's page directory
 *   5. Update TSS with new kernel stack
 *   6. Jump to Ring 3 at the ELF entry point
 *
 * THE USER STACK ON ENTRY:
 *
 *   The C runtime (crt0) expects this stack layout when main() is called:
 *
 *   [user_stack_top]
 *     [0]           ← padding (16-byte align)
 *     [envp[n]=NULL]← null terminator
 *     [envp[n-1]]   ← environment strings (pointers)
 *     ...
 *     [envp[0]]
 *     [argv[n]=NULL]← null terminator
 *     [argv[n-1]]   ← argument strings (pointers)
 *     ...
 *     [argv[0]]     ← pointer to program name string
 *     [argv]        ← pointer to argv array
 *     [argc]        ← argument count
 *     [NULL]        ← fake return address for _start
 *
 *   _start (in crt0) calls:
 *     exit(main(argc, argv, envp));
 *
 *   For our first programs, argc=1, argv=["program_name"], envp=NULL.
 *
 * ═══════════════════════════════════════════════════════════
 * USER STACK LOCATION:
 *
 *   We place the user stack at the top of user address space:
 *   0xBFFFF000 (just below the kernel at 0xC0000000).
 *   Size: 64KB initially (grows down from 0xBFFFF000).
 *
 *   The stack pointer starts at 0xBFFFF000 and grows downward.
 */

#include "exec.h"
#include "elf.h"
#include "../kernel.h"
#include "../memory/pmm.h"
#include "../memory/vmm.h"
#include "../memory/heap.h"
#include "../proc/process.h"
#include "../proc/scheduler.h"
#include "../gdt/tss.h"
#include "../syscall/usermode.h"

/* User stack configuration */
#define USER_STACK_TOP      0xBFFFF000  /* Top of user stack (grows down) */
#define USER_STACK_PAGES    16          /* 16 × 4KB = 64KB user stack     */
#define USER_STACK_BOTTOM   (USER_STACK_TOP - USER_STACK_PAGES * PAGE_SIZE)

/* ── exec_setup_stack: Allocate and map the user stack ──────── */
static bool exec_setup_stack(uint32_t* page_dir) {
    for (uint32_t va = USER_STACK_BOTTOM; va < USER_STACK_TOP; va += PAGE_SIZE) {
        uint32_t phys = pmm_alloc_page();
        if (!phys) return false;
        /* Zero the stack page */
        uint8_t* p = (uint8_t*)phys;
        for (uint32_t i = 0; i < PAGE_SIZE; i++) p[i] = 0;
        /* Map: user-accessible, writable */
        vmm_map_page(page_dir, va, phys, PAGE_PRESENT | PAGE_WRITE | PAGE_USER);
    }
    return true;
}

/* ── exec_push_args: Build argc/argv on the user stack ──────── */
/*
 * Returns the new stack pointer after arguments are placed.
 * We do this while running in the new process's address space
 * (after switching page directories).
 *
 * Stack layout we build (grows from user_stack_top downward):
 *   [0 / NULL return address]
 *   [argc = 1]
 *   [argv[0] = pointer to name string]
 *   [argv[1] = NULL]
 *   [name string bytes]
 */
static uint32_t exec_push_args(uint32_t stack_top, const char* prog_name) {
    uint32_t sp = stack_top;
    uint8_t* s  = (uint8_t*)sp;

    /* Helper: push a 32-bit value onto the user stack */
    #define PUSH32(val) do { sp -= 4; *(uint32_t*)sp = (uint32_t)(val); } while(0)

    /* Copy program name string to top of stack */
    int name_len = 0;
    while (prog_name[name_len]) name_len++;
    name_len++;  /* Include null terminator */

    sp -= name_len;
    /* Align down to 4 bytes */
    sp &= ~3;
    char* name_ptr = (char*)sp;
    for (int i = 0; i < name_len; i++) name_ptr[i] = prog_name[i];

    uint32_t name_addr = (uint32_t)name_ptr;

    /* Build argv array: [name_addr, NULL] */
    PUSH32(0);             /* argv[1] = NULL */
    PUSH32(name_addr);     /* argv[0] = &name */
    uint32_t argv_ptr = sp;

    /* Push argc, argv */
    PUSH32(0);             /* NULL return address (for _start) */
    PUSH32(0);             /* envp = NULL */
    PUSH32(argv_ptr);      /* argv */
    PUSH32(1);             /* argc = 1 */
    PUSH32(0);             /* fake return address for _start's call to main */

    #undef PUSH32
    return sp;
}

/* ── do_exec: Load and execute an ELF binary ────────────────── */
/*
 * This is the core of exec(). It:
 *   1. Loads the ELF into a new address space
 *   2. Allocates the user stack in that address space
 *   3. Switches the current process to use the new address space
 *   4. Jumps to Ring 3 at the ELF entry point
 *
 * NEVER returns on success (jumps to user mode).
 * Returns false on failure.
 */
bool do_exec(const char* path) {
    uint32_t* new_page_dir = NULL;
    uint32_t  entry_point  = 0;

    /* Step 1: Load ELF into a fresh address space */
    if (!elf_load(path, &new_page_dir, &entry_point)) {
        return false;
    }

    /* Step 2: Allocate user stack in the new address space */
    if (!exec_setup_stack(new_page_dir)) {
        vga_puts_color("  [EXEC] ", VGA_LRED);
        vga_puts("Failed to allocate user stack\n");
        return false;
    }

    /* Step 3: Get the program name (last component of path) */
    const char* prog_name = path;
    for (int i = 0; path[i]; i++) {
        if (path[i] == '/') prog_name = path + i + 1;
    }

    /* Step 4: Switch to the new address space temporarily to set up stack */
    vmm_switch_page_dir(new_page_dir);
    uint32_t user_sp = exec_push_args(USER_STACK_TOP, prog_name);
    vmm_switch_page_dir(vmm_get_kernel_dir());

    /* Step 5: Update the current process's page directory */
    process_t* curr = process_get_current();
    curr->page_dir = new_page_dir;

    /* Step 6: Update TSS.ESP0 so syscalls use this process's kernel stack */
    tss_set_kernel_stack(curr->kernel_stack);

    vga_puts_color("  [EXEC] ", VGA_LGREEN);
    vga_puts("Launching '");
    vga_puts(prog_name);
    vga_puts("' entry=");
    vga_put_hex(entry_point);
    vga_puts(" user_sp=");
    vga_put_hex(user_sp);
    vga_putchar('\n');

    /* Step 7: Switch to the new page directory and jump to Ring 3! */
    vmm_switch_page_dir(new_page_dir);
    jump_to_usermode(entry_point, user_sp);

    /* Never reached */
    return true;
}

/* ── sys_exec: execve syscall handler ───────────────────────── */
/*
 * Called from the syscall dispatcher when user code does:
 *   mov eax, SYS_EXEC (9)
 *   mov ebx, path_ptr
 *   int 0x80
 *
 * Returns -1 (exec failed) or never returns (exec succeeded).
 */
int32_t sys_exec_handler(const char* path) {
    if (!path) return -1;
    if (!do_exec(path)) return -1;
    return 0;   /* Never reached on success */
}
