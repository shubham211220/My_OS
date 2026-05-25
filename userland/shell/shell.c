/*
 * MyOS — Ring 3 User Shell
 * File: userland/shell/shell.c
 *
 * ═══════════════════════════════════════════════════════════
 * THE FIRST REAL USER-SPACE PROGRAM!
 *
 * This runs entirely in Ring 3 (user mode).
 * It has NO access to kernel internals — it can only talk
 * to the kernel through INT 0x80 syscalls.
 *
 * Supported commands:
 *   help     - list commands
 *   echo     - echo arguments
 *   pid      - print own PID
 *   sleep N  - sleep N milliseconds
 *   exit     - exit shell
 *
 * (File commands like ls/cat depend on VFS syscalls which
 *  are added when the kernel exposes them via SYS_READDIR
 *  and SYS_STAT — Phase 13)
 * ═══════════════════════════════════════════════════════════
 */
#include "../libc/stdio.h"
#include "../libc/syscall.h"

/* ── Command buffer ──────────────────────────────────────── */
#define CMD_MAX  128
static char g_cmd[CMD_MAX];

/* ── Parse first token (command name) ───────────────────── */
static int parse_cmd(const char* line, char* cmd, char* arg) {
    int i = 0;
    while (line[i] && line[i] != ' ') {
        cmd[i] = line[i]; i++;
    }
    cmd[i] = 0;
    if (line[i] == ' ') {
        int j = 0;
        i++;
        while (line[i]) arg[j++] = line[i++];
        arg[j] = 0;
    } else {
        arg[0] = 0;
    }
    return i;
}

/* ── String to int ──────────────────────────────────────── */
static int my_atoi(const char* s) {
    int v = 0, neg = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    return neg ? -v : v;
}

/* ── Shell main loop ─────────────────────────────────────── */
int main(void) {
    puts("\n");
    puts("  ╔══════════════════════════════════════╗\n");
    puts("  ║   MyOS User Shell  (Ring 3 / ELF)   ║\n");
    puts("  ║   PID: ");
    print_int(sys_getpid());
    puts("                            ║\n");
    puts("  ╚══════════════════════════════════════╝\n\n");

    while (1) {
        /* Prompt */
        puts("user@myos:~$ ");

        /* Read command */
        int len = readline(g_cmd, CMD_MAX);
        if (len == 0) { putchar('\n'); continue; }
        putchar('\n');

        /* Parse */
        char cmd[32], arg[96];
        parse_cmd(g_cmd, cmd, arg);

        /* Dispatch */
        if (strcmp(cmd, "help") == 0) {
            puts("  Commands:\n");
            puts("    help        - Show this help\n");
            puts("    echo <msg>  - Print a message\n");
            puts("    pid         - Show process ID\n");
            puts("    sleep <ms>  - Sleep milliseconds\n");
            puts("    add <a> <b> - Add two numbers\n");
            puts("    exit        - Exit the shell\n");

        } else if (strcmp(cmd, "echo") == 0) {
            puts(arg);
            putchar('\n');

        } else if (strcmp(cmd, "pid") == 0) {
            puts("  PID = ");
            print_int(sys_getpid());
            putchar('\n');

        } else if (strcmp(cmd, "sleep") == 0) {
            int ms = my_atoi(arg);
            if (ms <= 0) ms = 1000;
            puts("  Sleeping ");
            print_int(ms);
            puts(" ms...\n");
            sys_sleep(ms);
            puts("  Done.\n");

        } else if (strcmp(cmd, "add") == 0) {
            /* Parse two numbers from arg */
            char* space = strchr(arg, ' ');
            int a = 0, b = 0;
            if (space) {
                *space = 0;
                a = my_atoi(arg);
                b = my_atoi(space + 1);
            } else {
                a = my_atoi(arg);
            }
            puts("  Result: ");
            print_int(a + b);
            putchar('\n');

        } else if (strcmp(cmd, "exit") == 0 ||
                   strcmp(cmd, "quit") == 0) {
            puts("  Goodbye!\n");
            sys_exit(0);

        } else if (len > 0) {
            puts("  Unknown: ");
            puts(cmd);
            puts("\n  Type 'help' for commands.\n");
        }
    }

    sys_exit(0);
    return 0;
}
