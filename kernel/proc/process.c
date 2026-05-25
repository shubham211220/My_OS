/*
 * MyOS — Process Management Implementation
 * File: kernel/proc/process.c
 *
 * Manages creation, destruction, and state of all processes.
 * Works alongside the scheduler (scheduler.c) which decides WHICH
 * process runs next, and the context switcher (scheduler.asm)
 * which actually changes the CPU state.
 */

#include "process.h"
#include "scheduler.h"
#include "../kernel.h"
#include "../memory/pmm.h"
#include "../memory/vmm.h"
#include "../memory/heap.h"

/* ── Process table ──────────────────────────────────────────── */
/*
 * All PCBs live here. Using a static array is simpler than
 * dynamic allocation (which would create a circular dependency
 * — you need kmalloc to create a process, but kmalloc needs
 * the kernel to be running...).
 *
 * PID 0 is reserved for the idle process (always ready).
 * PID 1 is the first real kernel task.
 */
static process_t process_table[MAX_PROCESSES];
static uint32_t  next_pid = 0;

/* ── The idle process ───────────────────────────────────────── */
/*
 * The idle process runs when no other process is ready.
 * It just halts the CPU (power saving) until the next interrupt.
 * Without it, the scheduler would have nothing to run → crash.
 */
static void idle_task(void) {
    while (1) {
        __asm__ volatile ("hlt");   /* Sleep until next interrupt */
    }
}

/* ── process_init: Set up the initial kernel process ────────── */
void process_init(void) {
    /* Clear the process table */
    for (int i = 0; i < MAX_PROCESSES; i++) {
        process_table[i].state = PROCESS_DEAD;
        process_table[i].pid   = 0;
    }

    /*
     * Create the IDLE process (PID 0).
     * This represents the "current context" before multitasking starts.
     * Its context will be populated by the first context switch.
     */
    process_t* idle = &process_table[0];
    idle->pid      = next_pid++;
    idle->state    = PROCESS_RUNNING;
    idle->priority = 0;            /* Lowest priority */
    idle->time_slice = 1;
    for (int i = 0; i < PROCESS_NAME_MAX - 1; i++) {
        idle->name[i] = "idle"[i < 4 ? i : 3];
    }
    idle->name[4] = '\0';
    idle->page_dir = vmm_get_kernel_dir();
    idle->next = idle;
    idle->prev = idle;

    /* Set scheduler's current process */
    scheduler_init(idle);

    vga_puts_color("  [PROC] ", VGA_CYAN);
    vga_puts("Process manager initialized (idle PID=0)\n");
}

/* ── process_find_free_slot: Find an empty PCB slot ─────────── */
static process_t* process_find_free_slot(void) {
    for (int i = 0; i < MAX_PROCESSES; i++) {
        if (process_table[i].state == PROCESS_DEAD) {
            return &process_table[i];
        }
    }
    return NULL;    /* Table full */
}

/* ── process_create: Spawn a new kernel thread ──────────────── */
/*
 * WHAT HAPPENS WHEN WE CREATE A PROCESS:
 *
 * 1. Allocate a PCB slot
 * 2. Allocate a kernel stack (a fresh page of RAM)
 * 3. Set up the stack to look like we were interrupted mid-run:
 *      [EFLAGS] [CS] [EIP=entry_fn] ← what IRET will pop
 *    Plus the context save area that switch_context will restore
 * 4. Set context.esp to point to top of this prepared stack
 * 5. Add to the scheduler's run queue
 *
 * WHY SET UP A FAKE STACK?
 *   The context switch code does a RET (or IRET) to resume a process.
 *   A brand-new process has never been switched out, so it has no
 *   saved state. We fake the saved state so the first resume works.
 */
process_t* process_create(const char* name, void (*entry)(void), uint32_t priority) {
    /* Disable interrupts during process creation (atomic operation) */
    __asm__ volatile ("cli");

    process_t* proc = process_find_free_slot();
    if (!proc) {
        __asm__ volatile ("sti");
        return NULL;
    }

    /* Assign PID */
    proc->pid      = next_pid++;
    proc->state    = PROCESS_READY;
    proc->priority = (priority > 9) ? 9 : priority;
    proc->time_slice = 5 + priority;    /* Higher priority → more ticks */
    proc->total_ticks = 0;
    proc->exit_code   = 0;
    proc->page_dir    = vmm_get_kernel_dir();   /* Kernel threads share kernel space */

    /* Copy name */
    int i = 0;
    while (name[i] && i < PROCESS_NAME_MAX - 1) {
        proc->name[i] = name[i];
        i++;
    }
    proc->name[i] = '\0';

    /* ── Allocate kernel stack ──────────────────────────────── */
    /*
     * Allocate 2 physical pages = 8KB for the kernel stack.
     * The stack grows DOWN, so we give the process a pointer to
     * the TOP (high address) of the allocated region.
     */
    uint32_t stack_phys = pmm_alloc_pages(KERNEL_STACK_SIZE / PAGE_SIZE);
    if (!stack_phys) {
        proc->state = PROCESS_DEAD;
        __asm__ volatile ("sti");
        return NULL;
    }

    proc->kernel_stack_base = stack_phys;
    proc->kernel_stack      = stack_phys + KERNEL_STACK_SIZE;

    /*
     * ── Prepare the initial stack frame ─────────────────────
     *
     * We fake a stack that looks like the process was interrupted.
     * Our switch_context (in scheduler.asm) does:
     *   1. POPA (restores EAX,ECX,EDX,EBX,ESP,EBP,ESI,EDI)
     *   2. IRET (restores EIP, CS, EFLAGS from stack)
     *
     * So we pre-populate the stack with these values.
     *
     * Stack (grows DOWN, so we fill from bottom to top of struct):
     *   [esp+20] EFLAGS  = 0x202  (IF=1, always enable interrupts!)
     *   [esp+16] CS      = 0x08   (kernel code segment)
     *   [esp+12] EIP     = entry  (function to start running)
     *   [esp+8]  error   = 0      (dummy, matches isr format)
     *   [esp+4]  int_num = 0      (dummy)
     *   [esp+0]  → saved regs area (pusha equivalent)
     */
    uint32_t* stack = (uint32_t*)proc->kernel_stack;

    /* Push IRET frame (top of stack, highest addresses first): */
    *(--stack) = 0x00000202;        /* EFLAGS: IF=1 (interrupts enabled), reserved bit 1 = 1 */
    *(--stack) = 0x08;              /* CS: kernel code segment selector */
    *(--stack) = (uint32_t)entry;   /* EIP: start here when first scheduled */

    /* Push dummy general-purpose registers (matches pusha order): */
    /* PUSHA pushes: EAX ECX EDX EBX ESP EBP ESI EDI */
    *(--stack) = 0;     /* EDI */
    *(--stack) = 0;     /* ESI */
    *(--stack) = 0;     /* EBP */
    *(--stack) = 0;     /* ESP (ignored by POPA) */
    *(--stack) = 0;     /* EBX */
    *(--stack) = 0;     /* EDX */
    *(--stack) = 0;     /* ECX */
    *(--stack) = 0;     /* EAX */

    /* Save the prepared stack pointer in the context */
    proc->context.esp = (uint32_t)stack;
    proc->context.eip = (uint32_t)entry;
    proc->context.eflags = 0x202;

    /* ── Add to scheduler run queue ─────────────────────────── */
    scheduler_add_process(proc);

    __asm__ volatile ("sti");

    vga_puts_color("  [PROC] ", VGA_CYAN);
    vga_puts("Created process '");
    vga_puts(proc->name);
    vga_puts("' PID=");
    vga_put_int(proc->pid);
    vga_puts("\n");

    return proc;
}

/* ── process_exit: Terminate the current process ────────────── */
void process_exit(int code) {
    __asm__ volatile ("cli");

    process_t* curr = process_get_current();
    curr->exit_code = code;
    curr->state     = PROCESS_ZOMBIE;

    /* Free the kernel stack */
    pmm_free_pages(curr->kernel_stack_base, KERNEL_STACK_SIZE / PAGE_SIZE);

    vga_puts_color("  [PROC] ", VGA_CYAN);
    vga_puts("Process '");
    vga_puts(curr->name);
    vga_puts("' exited with code ");
    vga_put_int(code);
    vga_puts("\n");

    /* Force a reschedule — we can't return to a dead process */
    scheduler_yield();
    /* Never returns */
}

/* ── process_sleep: Block for N milliseconds ────────────────── */
void process_sleep(uint32_t ms) {
    extern uint32_t timer_get_ticks(void);
    process_t* curr = process_get_current();
    curr->sleep_until = timer_get_ticks() + ms;
    curr->state = PROCESS_SLEEPING;
    scheduler_yield();  /* Give up CPU until woken */
}

/* ── process_block / process_unblock ───────────────────────── */
void process_block(void) {
    __asm__ volatile ("cli");
    process_get_current()->state = PROCESS_BLOCKED;
    scheduler_yield();
}

void process_unblock(process_t* proc) {
    __asm__ volatile ("cli");
    proc->state = PROCESS_READY;
    __asm__ volatile ("sti");
}

/* ── process_get_current ────────────────────────────────────── */
process_t* process_get_current(void) {
    return scheduler_get_current();
}

uint32_t process_get_pid(void) {
    return process_get_current()->pid;
}

/* ── process_print_list: Debug — show all processes ─────────── */
void process_print_list(void) {
    static const char* state_names[] = {
        "READY", "RUNNING", "BLOCKED", "SLEEPING", "ZOMBIE", "DEAD"
    };

    vga_puts_color("\n  PID  NAME             STATE      PRI  TICKS\n", VGA_YELLOW);
    vga_puts_color("  ───  ───────────────  ─────────  ───  ─────\n", VGA_WHITE);

    for (int i = 0; i < MAX_PROCESSES; i++) {
        process_t* p = &process_table[i];
        if (p->state == PROCESS_DEAD) continue;

        vga_puts("  ");
        if (p->pid < 10) vga_puts(" ");
        vga_put_int(p->pid);
        vga_puts("   ");

        /* Print name, padded to 16 chars */
        int j = 0;
        while (p->name[j] && j < 16) { vga_putchar(p->name[j++]); }
        while (j++ < 16) vga_putchar(' ');

        vga_puts("  ");
        const char* state_str = state_names[p->state];
        vga_puts(state_str);
        int slen = 0; while(state_str[slen]) slen++;
        while (slen++ < 9) vga_putchar(' ');

        vga_puts("  ");
        vga_put_int(p->priority);
        vga_puts("    ");
        vga_put_int(p->total_ticks);
        vga_putchar('\n');
    }
}
