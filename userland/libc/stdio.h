/*
 * MyOS — Userland stdio / string library
 * File: userland/libc/stdio.h
 *
 * Minimal libc for user-space programs.
 * Everything is implemented without any host library.
 */
#ifndef LIBC_STDIO_H
#define LIBC_STDIO_H

#include "syscall.h"

/* Standard file descriptors */
#define STDIN  0
#define STDOUT 1
#define STDERR 2

/* ── String functions ─────────────────────────────────────── */
static inline int strlen(const char* s) {
    int n = 0; while (s[n]) n++; return n;
}

static inline void strcpy(char* d, const char* s) {
    while (*s) *d++ = *s++; *d = 0;
}

static inline int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline int strncmp(const char* a, const char* b, int n) {
    while (n-- && *a && *a == *b) { a++; b++; }
    return n < 0 ? 0 : (unsigned char)*a - (unsigned char)*b;
}

static inline char* strchr(const char* s, char c) {
    while (*s) { if (*s == c) return (char*)s; s++; }
    return 0;
}

static inline void memset(void* p, int v, int n) {
    char* b = (char*)p; while (n--) *b++ = (char)v;
}

static inline void memcpy(void* d, const void* s, int n) {
    char* dd = (char*)d; const char* ss = (const char*)s;
    while (n--) *dd++ = *ss++;
}

/* ── Output functions ─────────────────────────────────────── */
static inline void puts(const char* s) {
    sys_write(STDOUT, s, strlen(s));
}

static inline void putchar(char c) {
    sys_write(STDOUT, &c, 1);
}

static inline void puterr(const char* s) {
    sys_write(STDERR, s, strlen(s));
}

/* ── Number → string ─────────────────────────────────────── */
static inline void itoa(int v, char* buf) {
    if (v == 0) { buf[0]='0'; buf[1]=0; return; }
    int neg = (v < 0); if (neg) v = -v;
    char tmp[12]; int i = 0;
    while (v) { tmp[i++] = '0' + v % 10; v /= 10; }
    if (neg) tmp[i++] = '-';
    int j = 0;
    for (int k = i-1; k >= 0; k--) buf[j++] = tmp[k];
    buf[j] = 0;
}

static inline void print_int(int v) {
    char buf[12]; itoa(v, buf); puts(buf);
}

static inline void print_hex(unsigned int v) {
    char h[] = "0123456789ABCDEF";
    char buf[11]; buf[0]='0'; buf[1]='x';
    for (int i = 0; i < 8; i++)
        buf[2+i] = h[(v >> (28 - i*4)) & 0xF];
    buf[10] = 0; puts(buf);
}

/* ── Input ───────────────────────────────────────────────── */
/* Read one line from stdin into buf (max len-1 chars) */
static inline int readline(char* buf, int len) {
    int i = 0;
    while (i < len - 1) {
        char c;
        int r = sys_read(STDIN, &c, 1);
        if (r <= 0) break;
        if (c == '\n') break;
        if (c == '\r') continue;
        if (c == '\b') { if (i > 0) i--; continue; }
        buf[i++] = c;
    }
    buf[i] = 0;
    return i;
}

#endif /* LIBC_STDIO_H */
