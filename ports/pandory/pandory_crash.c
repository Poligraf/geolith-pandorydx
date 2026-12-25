/* A crash leaves its registers and memory map in the log (stderr). GEOLITH_NO_CRASH_NOTE=1 turns it off. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

static void put(const char *s) { if (write(2, s, strlen(s)) < 0) { } }
static void hex(const char *name, unsigned long v) {
    char b[24];
    int i = 0, sh = (int)sizeof(v) * 8 - 4;
    for (; sh >= 0; sh -= 4) b[i++] = "0123456789abcdef"[(v >> sh) & 15];
    b[i] = 0;
    put(name); put(b);
}
static void file(const char *path) {
    char b[512];
    int f = open(path, O_RDONLY), n;
    put("\n"); put(path); put(":\n");
    if (f < 0) return;
    while ((n = read(f, b, sizeof b)) > 0) if (write(2, b, n) < 0) break;
    close(f);
}
static void crash(int sig, siginfo_t *si, void *uc) {
    ucontext_t *u = uc;
    hex("\ncrash: signal ", sig); hex(" at address ", (uintptr_t)si->si_addr);
#if defined(__arm__)
    unsigned long *r = &u->uc_mcontext.arm_r0;
    static const char *n[] = { "\nr0 ", " r1 ", " r2 ", " r3 ", "\nr4 ", " r5 ", " r6 ", " r7 ", "\nr8 ", " r9 ", " r10 ", " fp ",
        "\nip ", " sp ", " lr ", " pc " };
    for (int i = 0; i < 16; ++i) hex(n[i], r[i]);
#else
    (void)u;
#endif
    file("/proc/self/maps"); file("/proc/self/status"); file("/proc/meminfo");
    raise(sig);
}
__attribute__((constructor)) static void crash_install(void) {
    static char stack[65536];
    stack_t ss;
    struct sigaction sa;
    static const int sigs[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    if (getenv("GEOLITH_NO_CRASH_NOTE")) return;
    memset(&ss, 0, sizeof ss); memset(&sa, 0, sizeof sa);
    ss.ss_sp = stack; ss.ss_size = sizeof stack;
    sigaltstack(&ss, 0);
    sa.sa_sigaction = crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    for (unsigned i = 0; i < sizeof sigs / sizeof sigs[0]; ++i) sigaction(sigs[i], &sa, 0);
}
