/*
 * MyOS — User Space C Runtime (crt0)
 * File: userland/crt0.c
 *
 * ═══════════════════════════════════════════════════════════
 * WHAT IS CRT0?
 *
 * "C Runtime 0" — the very first code that runs in a C program.
 * When the OS jumps to a program's entry point, it doesn't jump
 * to main() directly. It jumps to _start (defined here).
 *
 * _start's job:
 *   1. Set up a clean stack frame
 *   2. Call main()
 *   3. Call exit() with main's return value
 *
 * On Linux, the kernel sets up the stack before _start runs:
 *   [esp+0] = argc
 *   [esp+4] = argv[0] pointer
 *   [esp+8] = argv[1] pointer
 *   ...
 *
 * Our exec.c sets up a similar stack layout.
 *
 * WITHOUT crt0:
 *   If main() returns, execution falls off the end of .text.
 *   This causes a page fault or general protection fault.
 *   crt0 ensures we call exit() instead.
 *
 * ═══════════════════════════════════════════════════════════
 * WHY NOT JUST MAKE _start = main?
 *
 * The C spec says main() takes (argc, argv). Our exec.c puts
 * those on the stack. But _start also needs to receive them
 * from the stack (not as function args). This glue code does it.
 */

/* sys_exit syscall */
static void __exit(int code) {
    __asm__ volatile (
        "int $0x80"
        :
        : "a"(0), "b"(code)   /* SYS_EXIT=0, code in EBX */
    );
    while(1) {}
}

/* Prototype for user's main() */
extern int main(void);

/*
 * _start — ELF entry point.
 *
 * When exec() jumps here, the stack looks like:
 *   [ESP+0] = fake return address (0)
 *   [ESP+4] = argc
 *   [ESP+8] = argv pointer
 *   [ESP+12] = envp pointer
 *
 * We call main() with no args for simplicity.
 * (A full crt0 would pass argc/argv/envp to main.)
 */
void _start(void) {
    int ret = main();
    __exit(ret);
    /* Never reached */
    while(1) {}
}
