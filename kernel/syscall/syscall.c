/*
 * MyOS — System Call Table & Dispatcher
 * File: kernel/syscall/syscall.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT ARE SYSTEM CALLS?
 *
 * User-mode programs (Ring 3) cannot directly:
 *   - Access hardware (keyboard, disk, screen)
 *   - Allocate memory pages
 *   - Create/kill processes
 *   - Open/read/write files
 *
 * Why? Privilege separation. If any program could touch hardware
 * directly, a bug in one program could crash or corrupt everything.
 *
 * SYSTEM CALLS are the CONTROLLED GATEWAY. A user program says:
 *   "Kernel, please do X for me."
 * The kernel validates the request, does it safely, and returns.
 *
 * ═══════════════════════════════════════════════════════════
 * OUR SYSCALL ABI (Application Binary Interface):
 *
 *   EAX = syscall number (which service to call)
 *   EBX = argument 1
 *   ECX = argument 2
 *   EDX = argument 3
 *   ESI = argument 4
 *   EDI = argument 5
 *
 *   Return: EAX = result (0 or positive = success, negative = -errno)
 *
 * SYSCALL TABLE:
 *   0  = sys_exit     (EBX = exit code)
 *   1  = sys_write    (EBX = fd, ECX = buf ptr, EDX = length)
 *   2  = sys_read     (EBX = fd, ECX = buf ptr, EDX = length)
 *   3  = sys_open     (EBX = path ptr, ECX = flags)
 *   4  = sys_close    (EBX = fd)
 *   5  = sys_getpid   (returns current PID)
 *   6  = sys_sleep    (EBX = milliseconds)
 *   7  = sys_malloc   (EBX = size, returns pointer)
 *   8  = sys_free     (EBX = pointer)
 *   9  = sys_exec     (EBX = path ptr — Phase 8)
 *
 * ERROR CODES (negative EAX):
 *   -1  = EPERM   (permission denied)
 *   -2  = ENOENT  (no such file or directory)
 *   -9  = EBADF   (bad file descriptor)
 *   -12 = ENOMEM  (out of memory)
 *   -22 = EINVAL  (invalid argument)
 *   -38 = ENOSYS  (syscall not implemented)
 */

#include "syscall.h"
#include "../kernel.h"
#include "../idt/idt.h"
#include "../proc/process.h"
#include "../proc/scheduler.h"
#include "../memory/heap.h"
#include "../fs/vfs.h"
#include "../exec/exec.h"

/* ── Error codes (negative = error) ────────────────────────── */
#define EPERM    1
#define ENOENT   2
#define EBADF    9
#define ENOMEM  12
#define EINVAL  22
#define ENOSYS  38

#define ERR(code) (-(int32_t)(code))

/* ═══════════════════════════════════════════════════════════
 * INDIVIDUAL SYSCALL IMPLEMENTATIONS
 * ═══════════════════════════════════════════════════════════ */

/* ── sys_exit: Terminate the calling process ────────────────── */
static int32_t sys_exit(syscall_regs_t* r) {
    process_exit((int)r->ebx);
    return 0;   /* Never reached */
}

/* ── sys_write: Write to a file descriptor ──────────────────── */
/*
 * fd=1 (stdout) and fd=2 (stderr) write to the VGA terminal.
 * Other fds go through the VFS.
 *
 * IMPORTANT: The buffer pointer (ECX) comes from user space!
 * In a real OS we'd validate it (is it a valid user-space address?).
 * For now we trust it — security hardening comes later.
 */
static int32_t sys_write(syscall_regs_t* r) {
    int         fd  = (int)r->ebx;
    const char* buf = (const char*)r->ecx;
    uint32_t    len = r->edx;

    if (!buf || len == 0) return ERR(EINVAL);

    if (fd == 1 || fd == 2) {
        /* stdout / stderr → VGA terminal */
        for (uint32_t i = 0; i < len; i++) {
            vga_putchar(buf[i]);
        }
        return (int32_t)len;
    }

    /* Other fds → VFS */
    return vfs_write(fd, buf, len);
}

/* ── sys_read: Read from a file descriptor ──────────────────── */
/*
 * fd=0 (stdin) reads from the keyboard (blocking).
 * Other fds read from VFS.
 */
static int32_t sys_read(syscall_regs_t* r) {
    int      fd  = (int)r->ebx;
    char*    buf = (char*)r->ecx;
    uint32_t len = r->edx;

    if (!buf || len == 0) return ERR(EINVAL);

    if (fd == 0) {
        /* stdin → keyboard (blocking read) */
        extern char keyboard_getchar(void);
        uint32_t i = 0;
        while (i < len) {
            char c = keyboard_getchar();
            buf[i++] = c;
            if (c == '\n') break;  /* Line-buffered like a terminal */
        }
        return (int32_t)i;
    }

    return vfs_read(fd, buf, len);
}

/* ── sys_open: Open a file ──────────────────────────────────── */
static int32_t sys_open(syscall_regs_t* r) {
    const char* path  = (const char*)r->ebx;
    uint32_t    flags = r->ecx;

    if (!path) return ERR(EINVAL);

    int fd = vfs_open(path, flags);
    return (fd >= 0) ? fd : ERR(ENOENT);
}

/* ── sys_close: Close a file descriptor ────────────────────── */
static int32_t sys_close(syscall_regs_t* r) {
    int fd = (int)r->ebx;
    if (fd < 3) return ERR(EBADF);  /* Can't close stdin/out/err */
    vfs_close(fd);
    return 0;
}

/* ── sys_getpid: Return current process ID ──────────────────── */
static int32_t sys_getpid(syscall_regs_t* r) {
    (void)r;
    return (int32_t)process_get_pid();
}

/* ── sys_sleep: Sleep for N milliseconds ────────────────────── */
static int32_t sys_sleep(syscall_regs_t* r) {
    uint32_t ms = r->ebx;
    process_sleep(ms);
    return 0;
}

/* ── sys_malloc: Allocate heap memory ───────────────────────── */
static int32_t sys_malloc(syscall_regs_t* r) {
    uint32_t size = r->ebx;
    if (size == 0) return ERR(EINVAL);
    void* ptr = kmalloc(size);
    if (!ptr) return ERR(ENOMEM);
    return (int32_t)ptr;   /* Return pointer as integer */
}

/* ── sys_free: Free heap memory ─────────────────────────────── */
static int32_t sys_free(syscall_regs_t* r) {
    void* ptr = (void*)r->ebx;
    if (!ptr) return ERR(EINVAL);
    kfree(ptr);
    return 0;
}

/* ── sys_exec: Load and run an ELF binary ───────────────────── */
static int32_t sys_exec(syscall_regs_t* r) {
    const char* path = (const char*)r->ebx;
    if (!path) return ERR(EINVAL);
    bool ok = do_exec(path);
    return ok ? 0 : ERR(ENOENT);
}

/* ═══════════════════════════════════════════════════════════
 * SYSCALL DISPATCH TABLE
 *
 * This is a table of function pointers.
 * syscall_handler() indexes into this table using EAX.
 *
 * This design is identical to how Linux dispatches syscalls
 * via sys_call_table[] in arch/x86/entry/syscall_32.c.
 * ═══════════════════════════════════════════════════════════ */
typedef int32_t (*syscall_fn_t)(syscall_regs_t*);

static syscall_fn_t syscall_table[] = {
    /* 0 */ sys_exit,
    /* 1 */ sys_write,
    /* 2 */ sys_read,
    /* 3 */ sys_open,
    /* 4 */ sys_close,
    /* 5 */ sys_getpid,
    /* 6 */ sys_sleep,
    /* 7 */ sys_malloc,
    /* 8 */ sys_free,
    /* 9 */ sys_exec,
};

#define SYSCALL_COUNT (sizeof(syscall_table) / sizeof(syscall_table[0]))

/* ── syscall_handler: The C dispatcher ──────────────────────── */
/*
 * Called from syscall_entry.asm after registers are saved.
 * 'regs' points to the saved register state on the kernel stack.
 *
 * Return value goes into EAX of the calling user process.
 */
int32_t syscall_handler(syscall_regs_t* regs) {
    uint32_t num = regs->eax;  /* Syscall number from user's EAX */

    if (num >= SYSCALL_COUNT) {
        /* Unknown syscall — return ENOSYS */
        return ERR(ENOSYS);
    }

    /* Dispatch to the appropriate handler */
    return syscall_table[num](regs);
}

/* ── syscall_init: Register INT 0x80 in the IDT ─────────────── */
/*
 * We use IDT gate 0x80, with DPL=3 so user code can trigger it.
 * DPL=3 means: "user-mode code is allowed to call INT 0x80".
 * Without DPL=3, the CPU would raise a GPF when user code tries INT 0x80.
 */
void syscall_init(void) {
    extern void syscall_entry(void);   /* In syscall_entry.asm */

    /*
     * Register INT 0x80 with DPL=3 so Ring 3 code can call it.
     * idt_register_syscall() wraps the internal idt_set_gate()
     * with the IDT_USER_GATE (0xEE) attribute.
     */
    idt_register_syscall(0x80, (uint32_t)syscall_entry);

    vga_puts_color("  [SYSCALL] ", VGA_CYAN);
    vga_puts("INT 0x80 registered (");
    vga_put_int(SYSCALL_COUNT);
    vga_puts(" syscalls)\n");
}
