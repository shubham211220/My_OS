/*
 * MyOS — Round-Robin Scheduler
 * File: kernel/proc/scheduler.c
 *
 * ═══════════════════════════════════════════════════════════
 * HOW THE SCHEDULER WORKS
 *
 * We use ROUND-ROBIN scheduling with PRIORITY.
 *
 * PURE ROUND-ROBIN (no priority):
 *   Process A runs 1 tick → B runs 1 tick → C runs → A → ...
 *   Simple but ignores importance of tasks.
 *
 * PRIORITY ROUND-ROBIN (what we implement):
 *   Each process has a time_slice (number of ticks it gets).
 *   Higher priority → larger time_slice.
 *   When a process uses its slice, it goes to the back of the queue.
 *
 *   Priority 0 (idle):   1 tick
 *   Priority 5 (normal): 10 ticks
 *   Priority 9 (high):   18 ticks
 *
 * PREEMPTIVE vs COOPERATIVE:
 *   - COOPERATIVE: A process runs until it voluntarily yields.
 *     Easy to implement. Badly written programs stall everything.
 *   - PREEMPTIVE: Timer interrupt forces a context switch.
 *     What we implement. Much fairer. What Linux/Windows use.
 *
 * OUR PREEMPTION MODEL:
 *   - Timer IRQ fires every 1ms
 *   - scheduler_tick() is called from the timer handler
 *   - It decrements the current process's time_slice
 *   - When time_slice hits 0 → switch to next READY process
 *
 * SLEEPING PROCESSES:
 *   A sleeping process has state=SLEEPING and sleep_until=T.
 *   Each tick, we check if current_tick >= sleep_until.
 *   If yes, we set state=READY so it can be scheduled again.
 *
 * ═══════════════════════════════════════════════════════════
 * THE CONTEXT SWITCH (the magic moment)
 *
 * When we decide to switch from Process A to Process B:
 *
 *   1. Save A's stack pointer → A->context.esp
 *      (EIP is already on A's stack from the interrupt return path)
 *   2. Load B's stack pointer ← B->context.esp
 *   3. RET/IRET resumes B at B's saved EIP
 *
 * The actual register save/restore is done in scheduler.asm.
 * We call it from here.
 */

#include "scheduler.h"
#include "process.h"
#include "../kernel.h"
#include "../drivers/timer.h"

/* ── Scheduler state ────────────────────────────────────────── */
static process_t* current_process = NULL;   /* Currently running process  */
static process_t* run_queue_head  = NULL;   /* Circular doubly linked list */
static uint32_t   process_count   = 0;      /* Total active processes      */

/* ── scheduler_init: Set the initial (idle) process ─────────── */
void scheduler_init(process_t* idle) {
    current_process = idle;
    run_queue_head  = idle;
    process_count   = 1;
}

/* ── scheduler_add_process: Insert into run queue ───────────── */
void scheduler_add_process(process_t* proc) {
    if (!run_queue_head) {
        /* First process — circular list with 1 node */
        run_queue_head = proc;
        proc->next = proc;
        proc->prev = proc;
    } else {
        /* Insert before head (at tail of circular list) */
        process_t* tail = run_queue_head->prev;
        tail->next         = proc;
        proc->prev         = tail;
        proc->next         = run_queue_head;
        run_queue_head->prev = proc;
    }
    process_count++;
}

/* ── scheduler_remove_process: Remove from run queue ────────── */
void scheduler_remove_process(process_t* proc) {
    if (process_count <= 1) return;     /* Never remove the last process */

    if (proc == run_queue_head) {
        run_queue_head = proc->next;
    }
    proc->prev->next = proc->next;
    proc->next->prev = proc->prev;
    proc->next = NULL;
    proc->prev = NULL;
    process_count--;
}

/* ── scheduler_get_current: Return running process ──────────── */
process_t* scheduler_get_current(void) {
    return current_process;
}

/* ── scheduler_pick_next: Choose the next process to run ────── */
/*
 * ALGORITHM:
 *   1. Start from current->next
 *   2. Skip BLOCKED, ZOMBIE, DEAD, SLEEPING (unless wake time reached)
 *   3. Return first READY process found
 *   4. If none found, return idle (PID 0, always READY)
 *
 * We also check sleeping processes here — if their wake time
 * has passed, we transition them back to READY.
 */
static process_t* scheduler_pick_next(void) {
    uint32_t ticks = timer_get_ticks();
    process_t* candidate = current_process->next;

    /* Scan the circular list (max one full cycle) */
    for (uint32_t i = 0; i < process_count; i++) {
        /* Wake up sleeping processes whose time has come */
        if (candidate->state == PROCESS_SLEEPING) {
            if (ticks >= candidate->sleep_until) {
                candidate->state = PROCESS_READY;
            }
        }

        if (candidate->state == PROCESS_READY) {
            return candidate;
        }

        candidate = candidate->next;
    }

    /* No ready process found — go back to current if it's still running */
    if (current_process->state == PROCESS_RUNNING ||
        current_process->state == PROCESS_READY) {
        return current_process;
    }

    /* Absolute fallback — return the idle process (PID 0 is always first) */
    return run_queue_head;
}

/* ── switch_context: Assembly context switch (in scheduler.asm) */
extern void switch_context(uint32_t* old_esp, uint32_t new_esp);

/* ── scheduler_switch: Perform the actual context switch ────── */
static void scheduler_switch(process_t* next) {
    if (next == current_process) return;    /* Already running */

    process_t* old = current_process;

    /* Reset time slice for the new process */
    next->time_slice = 5 + next->priority * 2;

    /* Update states */
    if (old->state == PROCESS_RUNNING) {
        old->state = PROCESS_READY;
    }
    next->state = PROCESS_RUNNING;

    current_process = next;

    /*
     * THE CRITICAL CALL:
     * switch_context saves old's ESP, loads next's ESP.
     * When switch_context returns, we're running in 'next's stack.
     *
     * After this call returns, 'next' is executing.
     * 'old' is frozen — it will resume here when switched back.
     */
    switch_context(&old->context.esp, next->context.esp);
}

/* ── scheduler_tick: Called every timer interrupt ───────────── */
/*
 * This is the HEART of preemptive multitasking.
 * Called from the timer IRQ handler (IRQ0) every millisecond.
 *
 * We cannot do a full context switch here because we're inside
 * an interrupt handler. Instead, we set a "need_reschedule" flag
 * and the switch happens when the IRQ handler returns.
 *
 * For simplicity (and to keep the tutorial clear), we do the
 * switch directly here — this is safe because IRQ handlers
 * already save all registers.
 */
void scheduler_tick(void) {
    if (!current_process) return;

    current_process->total_ticks++;

    /* Decrement remaining time slice */
    if (current_process->time_slice > 0) {
        current_process->time_slice--;
    }

    /* Check sleeping processes while we're here */
    process_t* p = run_queue_head;
    uint32_t ticks = timer_get_ticks();
    for (uint32_t i = 0; i < process_count; i++) {
        if (p->state == PROCESS_SLEEPING && ticks >= p->sleep_until) {
            p->state = PROCESS_READY;
        }
        p = p->next;
    }

    /* Time to switch? */
    if (current_process->time_slice == 0) {
        process_t* next = scheduler_pick_next();
        if (next != current_process) {
            scheduler_switch(next);
        } else {
            /* Reset slice if we're the only READY process */
            current_process->time_slice = 5 + current_process->priority * 2;
        }
    }
}

/* ── scheduler_yield: Voluntarily give up CPU ───────────────── */
void scheduler_yield(void) {
    __asm__ volatile ("cli");
    current_process->time_slice = 0;    /* Force switch on next tick */
    process_t* next = scheduler_pick_next();
    if (next != current_process) {
        scheduler_switch(next);
    }
    __asm__ volatile ("sti");
}

/* ── scheduler_start: Begin preemptive multitasking ─────────── */
/*
 * Called once after all initial processes are created.
 * Registers the scheduler_tick with the timer IRQ.
 *
 * From this point, every timer interrupt causes a potential
 * context switch. Multitasking is LIVE.
 */
void scheduler_start(void) {
    extern void irq_register_handler(uint8_t irq, void* handler);
    /* We need to register our tick function with the timer IRQ (IRQ0) */
    /* The timer already has a basic callback — we need to chain it */
    /* For now, scheduler_tick is called directly from the timer callback */

    vga_puts_color("  [SCHED] ", VGA_CYAN);
    vga_puts("Scheduler started — preemptive multitasking ACTIVE\n");
}
