/*
 * MyOS — Process Management
 * File: kernel/proc/process.h
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS A PROCESS?
 *
 * A process is a PROGRAM IN EXECUTION. Each process has:
 *   - Its own CPU register state (snapshot of the CPU)
 *   - Its own stack (independent call chains)
 *   - Its own virtual address space (page directory)
 *   - A unique Process ID (PID)
 *   - A state (running, ready, blocked, zombie)
 *
 * PROCESS vs THREAD:
 *   - Process: separate address space, heavier weight
 *   - Thread:  shares address space with siblings, lighter weight
 *   We implement kernel threads first (shared kernel address space).
 *
 * ═══════════════════════════════════════════════════════════
 * THE PROCESS CONTROL BLOCK (PCB)
 *
 * The PCB is the kernel's "dossier" on a process.
 * When a process is switched OUT, the scheduler saves the CPU
 * state into its PCB. When switched back IN, it restores from PCB.
 *
 * CONTEXT SWITCH FLOW:
 *
 *   Timer IRQ fires (every 1ms)
 *         │
 *         ▼
 *   scheduler_tick() called
 *         │
 *         ▼
 *   Save current CPU state → current_process->context
 *         │
 *         ▼
 *   Pick next process (round-robin)
 *         │
 *         ▼
 *   Load next CPU state ← next_process->context
 *         │
 *         ▼
 *   IRET — execution resumes in the new process
 *
 * ═══════════════════════════════════════════════════════════
 * CPU CONTEXT (what we save/restore)
 *
 * Every register that a process uses must be saved:
 *   - General purpose: EAX, EBX, ECX, EDX, ESI, EDI, EBP
 *   - Stack pointer: ESP
 *   - Instruction pointer: EIP (where to resume execution)
 *   - Flags: EFLAGS (zero flag, carry flag, interrupt flag, etc.)
 *   - Segments: CS, DS, SS (code, data, stack segments)
 *
 * ═══════════════════════════════════════════════════════════
 * PROCESS STATES:
 *
 *   READY    → Waiting to be scheduled (has CPU time allocated)
 *   RUNNING  → Currently executing on the CPU (only 1 at a time)
 *   BLOCKED  → Waiting for I/O or event (not schedulable)
 *   SLEEPING → Waiting for a timeout (timer-based wakeup)
 *   ZOMBIE   → Finished but parent hasn't collected exit status
 *   DEAD     → Can be cleaned up and removed
 *
 *       ┌─────────────────────────────────────┐
 *       │  READY ←──────────────── RUNNING   │
 *       │    │    (timer preemption)   │      │
 *       │    │                        │      │
 *       │    ▼                        ▼      │
 *       │  BLOCKED ──────────► SLEEPING     │
 *       │  (I/O wait)  wakeup  (sleep())   │
 *       │                                   │
 *       │  RUNNING ──────────────► ZOMBIE  │
 *       │           (exit())               │
 *       └─────────────────────────────────────┘
 */

#ifndef PROCESS_H
#define PROCESS_H

#include "../kernel.h"

/* ── Process states ─────────────────────────────────────────── */
typedef enum {
    PROCESS_READY    = 0,   /* Ready to run                */
    PROCESS_RUNNING  = 1,   /* Currently on CPU            */
    PROCESS_BLOCKED  = 2,   /* Waiting for I/O             */
    PROCESS_SLEEPING = 3,   /* Waiting for timer           */
    PROCESS_ZOMBIE   = 4,   /* Exited, not yet cleaned up  */
    PROCESS_DEAD     = 5,   /* Can be freed                */
} process_state_t;

/* ── CPU Context (saved/restored during context switch) ──────── */
/*
 * This struct must match EXACTLY the order that our assembly
 * context switch routine pushes/pops registers.
 * __attribute__((packed)) ensures no padding is added.
 */
typedef struct {
    /* Pushed manually by switch_context() in scheduler.asm */
    uint32_t edi;
    uint32_t esi;
    uint32_t ebp;
    uint32_t esp;       /* Stack pointer of this process    */
    uint32_t ebx;
    uint32_t edx;
    uint32_t ecx;
    uint32_t eax;
    /* EIP is implicit — it's the return address on the stack */
    uint32_t eip;       /* Where to resume execution        */
    uint32_t eflags;    /* CPU flags (must have IF=1!)      */
} __attribute__((packed)) cpu_context_t;

/* ── Process Control Block (PCB) ────────────────────────────── */
#define PROCESS_NAME_MAX    32
#define KERNEL_STACK_SIZE   8192    /* 8KB kernel stack per process */

typedef struct process {
    /* Identity */
    uint32_t         pid;               /* Process ID (unique)          */
    char             name[PROCESS_NAME_MAX]; /* Human-readable name      */

    /* CPU state — saved here when process is not running */
    cpu_context_t    context;

    /* Memory */
    uint32_t*        page_dir;          /* Page directory (own addr space) */
    uint32_t         kernel_stack;      /* Top of kernel stack              */
    uint32_t         kernel_stack_base; /* Bottom of kernel stack           */
    uint32_t         user_stack;        /* User-mode stack (Phase 8)        */

    /* Scheduling */
    process_state_t  state;             /* Current state                    */
    uint32_t         priority;          /* Priority (0=lowest, 9=highest)   */
    uint32_t         time_slice;        /* Ticks remaining in current slice  */
    uint32_t         total_ticks;       /* Total CPU time used              */
    uint32_t         sleep_until;       /* Wake up at this tick (SLEEPING)   */

    /* Exit info */
    int              exit_code;         /* Value passed to exit()           */

    /* Linked list — all processes in a circular list */
    struct process*  next;
    struct process*  prev;
} process_t;

/* ── Process API ────────────────────────────────────────────── */
void      process_init(void);
process_t* process_create(const char* name, void (*entry)(void), uint32_t priority);
void      process_exit(int code);
process_t* process_get_current(void);
uint32_t  process_get_pid(void);
void      process_sleep(uint32_t ms);
void      process_block(void);
void      process_unblock(process_t* proc);
void      process_print_list(void);

/* Maximum number of concurrent processes */
#define MAX_PROCESSES   64

#endif /* PROCESS_H */
