/*
 * MyOS — First User-Mode Program
 * File: kernel/syscall/user_init.c
 *
 * THIS IS THE FIRST PROGRAM TO RUN IN RING 3.
 *
 * It doesn't use any C library (libc doesn't exist yet).
 * It can only talk to the kernel via INT 0x80 syscalls.
 *
 * We define our own tiny syscall wrappers here using inline assembly.
 * In a real OS these would be in a "libc" or "libsyscall" library.
 *
 * NOTE: This code is compiled as part of the kernel binary but
 * eventually (Phase 8) we'll load separate ELF executables from disk.
 * For now, the kernel jumps into user_init() via jump_to_usermode().
 */

/* ── Minimal syscall wrappers using inline assembly ─────────── */
/*
 * These mirror what Linux's syscall(2) function does:
 *   1. Load syscall number into EAX
 *   2. Load arguments into EBX, ECX, EDX
 *   3. INT 0x80 — trap to kernel
 *   4. Return value is in EAX
 */

static inline int syscall0(int num) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num)
        : "memory"
    );
    return ret;
}

static inline int syscall1(int num, int a) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a)
        : "memory"
    );
    return ret;
}

static inline int syscall3(int num, int a, int b, int c) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a), "c"(b), "d"(c)
        : "memory"
    );
    return ret;
}

/* ── User-space "libc" functions (no real libc!) ────────────── */

static void user_write(const char* msg, unsigned int len) {
    /* SYS_WRITE = 1, fd = 1 (stdout) */
    syscall3(1, 1, (int)msg, (int)len);
}

static void user_puts(const char* s) {
    unsigned int len = 0;
    while (s[len]) len++;
    user_write(s, len);
}

static int user_getpid(void) {
    return syscall0(5);  /* SYS_GETPID = 5 */
}

static void user_sleep(unsigned int ms) {
    syscall1(6, (int)ms);  /* SYS_SLEEP = 6 */
}

static void user_exit(int code) {
    syscall1(0, code);  /* SYS_EXIT = 0 */
    /* Never returns */
    while (1) {}
}

/* ── Helper: print integer (no printf, no libc!) ────────────── */
static void user_put_int(int v) {
    if (v == 0) { user_puts("0"); return; }
    char buf[12];
    int  i = 0;
    if (v < 0) { user_puts("-"); v = -v; }
    while (v > 0) { buf[i++] = '0' + v % 10; v /= 10; }
    /* Reverse */
    char out[12]; int j = 0;
    for (int k = i-1; k >= 0; k--) out[j++] = buf[k];
    out[j] = '\0';
    user_puts(out);
}

/* ═══════════════════════════════════════════════════════════
 * THE FIRST USER PROGRAM
 *
 * This is what runs in Ring 3 — user space!
 * No kernel symbols, no kernel stack, no direct hardware access.
 * Only INT 0x80 for everything.
 * ═══════════════════════════════════════════════════════════ */
void user_init(void) {
    user_puts("\n");
    user_puts("  ╔════════════════════════════════════════╗\n");
    user_puts("  ║  Hello from USER MODE (Ring 3)!        ║\n");
    user_puts("  ║  This code runs WITHOUT kernel privs   ║\n");
    user_puts("  ╚════════════════════════════════════════╝\n");
    user_puts("\n");

    user_puts("  [user] PID = ");
    user_put_int(user_getpid());
    user_puts("\n");

    user_puts("  [user] Sleeping 500ms via SYS_SLEEP...\n");
    user_sleep(500);
    user_puts("  [user] Awake!\n");

    user_puts("  [user] Writing 3 lines via SYS_WRITE:\n");
    for (int i = 1; i <= 3; i++) {
        user_puts("         Line ");
        user_put_int(i);
        user_puts(" from Ring 3\n");
    }

    user_puts("\n  [user] user_init() complete. Calling SYS_EXIT.\n");
    user_exit(0);
}
