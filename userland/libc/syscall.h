/*
 * MyOS — Userland C Library (libc)
 * File: userland/libc/syscall.h
 *
 * Thin wrappers around INT 0x80 syscalls for user programs.
 * No glibc. No POSIX. Just our own syscall ABI.
 *
 * Syscall convention (matches syscall.h in kernel):
 *   EAX = syscall number
 *   EBX = arg1, ECX = arg2, EDX = arg3
 *   Return value in EAX
 */
#ifndef LIBC_SYSCALL_H
#define LIBC_SYSCALL_H

/* Syscall numbers (must match kernel/syscall/syscall.h) */
#define SYS_EXIT    0
#define SYS_WRITE   1
#define SYS_READ    2
#define SYS_OPEN    3
#define SYS_CLOSE   4
#define SYS_GETPID  5
#define SYS_SLEEP   6
#define SYS_MALLOC  7
#define SYS_FREE    8
#define SYS_EXEC    9

/* ── Raw syscall wrappers ────────────────────────────────── */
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

static inline int syscall1(int num, int a1) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a1)
        : "memory"
    );
    return ret;
}

static inline int syscall2(int num, int a1, int a2) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a1), "c"(a2)
        : "memory"
    );
    return ret;
}

static inline int syscall3(int num, int a1, int a2, int a3) {
    int ret;
    __asm__ volatile (
        "int $0x80"
        : "=a"(ret)
        : "a"(num), "b"(a1), "c"(a2), "d"(a3)
        : "memory"
    );
    return ret;
}

/* ── High-level wrappers ─────────────────────────────────── */
static inline void sys_exit(int code) {
    syscall1(SYS_EXIT, code);
}
static inline int sys_write(int fd, const void* buf, int len) {
    return syscall3(SYS_WRITE, fd, (int)buf, len);
}
static inline int sys_read(int fd, void* buf, int len) {
    return syscall3(SYS_READ, fd, (int)buf, len);
}
static inline int sys_open(const char* path, int flags) {
    return syscall2(SYS_OPEN, (int)path, flags);
}
static inline int sys_close(int fd) {
    return syscall1(SYS_CLOSE, fd);
}
static inline int sys_getpid(void) {
    return syscall0(SYS_GETPID);
}
static inline void sys_sleep(int ms) {
    syscall1(SYS_SLEEP, ms);
}
static inline void* sys_malloc(int size) {
    return (void*)syscall1(SYS_MALLOC, size);
}
static inline void sys_free(void* ptr) {
    syscall1(SYS_FREE, (int)ptr);
}

#endif /* LIBC_SYSCALL_H */
