/* wlog.h - a log of the writes the driver makes to chosen registers, in order.
 * Plain memory at the registers (sim.h) keeps only the last value written, so
 * "unlock key first, then the reload" cannot be seen. This makes the page that
 * holds the registers read-only: the first store faults (SIGSEGV), the handler
 * opens the page and sets the x86 trap flag, the store completes, and the
 * single-step trap (SIGTRAP) records the address and the value now in memory
 * and closes the page again. The driver is the real, unchanged object code.
 * Host is x86-64 Linux (as the rest of the tests assume for the address map),
 * or x86-64 macOS (under Rosetta on Apple Silicon): there a store to a read-only
 * page raises SIGBUS, and the thread state is uc_mcontext->__ss.
 * Every 32-bit-or-narrower store to a watched page is logged, the test's own
 * HW() stores too: call wlog_clear() before the action under test. */
#ifndef FW_WLOG_H
#define FW_WLOG_H

#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

#ifdef __APPLE__
#define WLOG_EFLAGS(ctx) (((ucontext_t *)(ctx))->uc_mcontext->__ss.__rflags)
#else
#ifndef REG_EFL
#define REG_EFL 17 /* index of EFLAGS in gregs (x86-64, glibc) */
#endif
#define WLOG_EFLAGS(ctx) (((ucontext_t *)(ctx))->uc_mcontext.gregs[REG_EFL])
#endif

struct wlog_entry {
    uintptr_t addr;
    uint32_t val;
};

#define WLOG_MAX 1024u
#define WLOG_PAGES 4u
static struct wlog_entry wlog_buf[WLOG_MAX];
static unsigned wlog_n;
static uintptr_t wlog_pages[WLOG_PAGES];
static unsigned wlog_npages;
static uintptr_t wlog_cur_addr, wlog_cur_page;

static int wlog_watched(uintptr_t a)
{
    for (unsigned i = 0; i < wlog_npages; i++) {
        if (wlog_pages[i] == (a & ~0xFFFul)) {
            return 1;
        }
    }
    return 0;
}

static void wlog_segv(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    uintptr_t a = (uintptr_t)si->si_addr;
    if (!wlog_watched(a)) {
        signal(sig, SIG_DFL); /* a real crash: fault again, die */
        return;
    }
    wlog_cur_addr = a;
    wlog_cur_page = a & ~0xFFFul;
    mprotect((void *)wlog_cur_page, 0x1000, PROT_READ | PROT_WRITE);
    WLOG_EFLAGS(ctx) |= 0x100; /* TF: trap after one insn */
}

static void wlog_trap(int sig, siginfo_t *si, void *ctx)
{
    (void)sig;
    (void)si;
    WLOG_EFLAGS(ctx) &= ~0x100u;
    if (wlog_cur_page) {
        if (wlog_n < WLOG_MAX) {
            wlog_buf[wlog_n].addr = wlog_cur_addr;
            wlog_buf[wlog_n].val = *(volatile uint32_t *)(wlog_cur_addr & ~3ul);
            wlog_n++;
        }
        mprotect((void *)wlog_cur_page, 0x1000, PROT_READ);
        wlog_cur_page = 0;
    }
}

/* Watch the page that holds `reg` (any register address). */
__attribute__((unused)) static void wlog_watch(const volatile void *reg)
{
    static int installed;
    if (!installed) {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_flags = SA_SIGINFO | SA_NODEFER;
        sa.sa_sigaction = wlog_segv;
        sigaction(SIGSEGV, &sa, NULL);
#ifdef __APPLE__
        sigaction(SIGBUS, &sa, NULL);
#endif
        sa.sa_sigaction = wlog_trap;
        sigaction(SIGTRAP, &sa, NULL);
        installed = 1;
    }
    uintptr_t page = (uintptr_t)reg & ~0xFFFul;
    if (!wlog_watched(page) && wlog_npages < WLOG_PAGES) {
        wlog_pages[wlog_npages++] = page;
    }
    mprotect((void *)page, 0x1000, PROT_READ);
}

__attribute__((unused)) static void wlog_clear(void)
{
    wlog_n = 0;
}

/* The values written to `reg`, in order, as the entries of `wlog_buf`. */
__attribute__((unused)) static unsigned wlog_count(const volatile void *reg)
{
    unsigned n = 0;
    for (unsigned i = 0; i < wlog_n; i++) {
        n += wlog_buf[i].addr == (uintptr_t)reg;
    }
    return n;
}

/* The k-th value written to `reg` since wlog_clear(), or 0xDEADBEEF. */
__attribute__((unused)) static uint32_t wlog_val(const volatile void *reg, unsigned k)
{
    for (unsigned i = 0; i < wlog_n; i++) {
        if (wlog_buf[i].addr == (uintptr_t)reg && k-- == 0u) {
            return wlog_buf[i].val;
        }
    }
    return 0xDEADBEEFu;
}

#endif
