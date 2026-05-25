/*
 * MyOS — First User Space Program (ELF binary)
 * File: userland/hello/hello.c
 *
 * This program is compiled SEPARATELY from the kernel using the
 * i686-elf-gcc cross-compiler with our custom linker script.
 * It produces an ELF32 binary that the kernel loads and executes.
 *
 * ═══════════════════════════════════════════════════════════
 * NO LIBC — we implement everything from scratch.
 *
 * System call interface (same as kernel/syscall/syscall.h):
 *   EAX = syscall number
 *   EBX = arg1, ECX = arg2, EDX = arg3
 *   int $0x80
 *   Return value in EAX
 * ═══════════════════════════════════════════════════════════
 */

/* ── Inline syscall helpers ─────────────────────────────────── */
static inline int sys1(int num, int a) {
    int r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(num), "b"(a));
    return r;
}
static inline int sys3(int num, int a, int b, int c) {
    int r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(num), "b"(a), "c"(b), "d"(c));
    return r;
}
static inline int sys0(int num) {
    int r;
    __asm__ volatile ("int $0x80" : "=a"(r) : "a"(num));
    return r;
}

/* ── Syscall wrappers ────────────────────────────────────────── */
static void write(int fd, const char* buf, int len) {
    sys3(1, fd, (int)buf, len);
}
static void exit_proc(int code) {
    sys1(0, code);
    while(1) {}
}
static int getpid(void) {
    return sys0(5);
}
static void sleep_ms(int ms) {
    sys1(6, ms);
}

/* ── String helpers (no libc!) ──────────────────────────────── */
static int strlen(const char* s) {
    int n = 0; while(s[n]) n++; return n;
}
static void print(const char* s) {
    write(1, s, strlen(s));
}
static void print_int(int v) {
    if (v == 0) { write(1, "0", 1); return; }
    char buf[12]; int i = 0;
    if (v < 0) { write(1, "-", 1); v = -v; }
    while (v > 0) { buf[i++] = '0' + v % 10; v /= 10; }
    char out[12]; int j = 0;
    for (int k = i-1; k >= 0; k--) out[j++] = buf[k];
    write(1, out, j);
}

/* ══════════════════════════════════════════════════════════════
 * MAIN — This runs in Ring 3, fully isolated from the kernel.
 * All communication with the OS goes through INT 0x80.
 * ══════════════════════════════════════════════════════════════ */
int main(void) {
    print("\n");
    print("  ╔═══════════════════════════════════════════╗\n");
    print("  ║  Hello from Ring 3 ELF Process!          ║\n");
    print("  ║  Loaded from disk, running in user space  ║\n");
    print("  ╚═══════════════════════════════════════════╝\n\n");

    print("  PID:  "); print_int(getpid()); print("\n");
    print("  Mode: Ring 3 (user mode)\n");
    print("  ABI:  INT 0x80 syscalls\n\n");

    print("  Counting to 5 with 200ms sleep:\n");
    for (int i = 1; i <= 5; i++) {
        print("  -> "); print_int(i); print("\n");
        sleep_ms(200);
    }

    print("\n  hello: Done! Exiting with code 42.\n");
    exit_proc(42);
    return 0;
}
