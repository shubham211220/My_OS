#ifndef SYSCALL_H
#define SYSCALL_H
#include "../kernel.h"

/* ── Saved register state passed to syscall_handler ─────────── */
/*
 * This MUST match the order that syscall_entry.asm pushes registers.
 * Order from stack top after pusha + segment pushes:
 *   gs, fs, es, ds, edi, esi, ebp, esp, ebx, edx, ecx, eax
 * Then below that (pushed by CPU on interrupt):
 *   eip, cs, eflags, user_esp, user_ss
 */
typedef struct {
    /* Pushed by us (segment registers) */
    uint32_t gs, fs, es, ds;
    /* Pushed by PUSHA (in reverse order: edi first pushed → highest addr) */
    uint32_t edi, esi, ebp, esp_dummy;
    uint32_t ebx, edx, ecx, eax;   /* EAX = syscall number */
    /* Pushed by CPU (interrupt frame) */
    uint32_t eip;
    uint32_t cs;
    uint32_t eflags;
    uint32_t user_esp;  /* Only present on privilege change (Ring 3 → Ring 0) */
    uint32_t user_ss;
} __attribute__((packed)) syscall_regs_t;

/* ── Syscall numbers ─────────────────────────────────────────── */
#define SYS_EXIT    0
#define SYS_WRITE   1
#define SYS_READ    2
#define SYS_OPEN    3
#define SYS_CLOSE   4
#define SYS_GETPID  5
#define SYS_SLEEP   6
#define SYS_MALLOC  7
#define SYS_FREE    8

/* ── Kernel API ──────────────────────────────────────────────── */
void    syscall_init(void);
int32_t syscall_handler(syscall_regs_t* regs);

#endif
