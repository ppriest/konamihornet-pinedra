// SPDX-License-Identifier: GPL-3.0-or-later
// Where the port's game thread spends its time. Linked in place of dynarec.o, whose tables it reads: build/arm/gradius4_prof.
//   PROFILE=<file>:<first frame at 24 kHz> gradius4_prof <game> ...        a sample every 0.25 ms, written at the end; tools/profile_report.py
// The signal cuts the sleep before a vblank short, so the wait for it shows as link_waiting; that is not work.
// The file: 8 words (magic, samples, words in a sample, blocks, bytes of code, address of the code, 0, 0); the samples: frame, pc, lr, sp,
// then words from the stack; the blocks: PPC address, ARM start, ARM end; the code.
#define _GNU_SOURCE
#include "../src/ppc/dynarec.c"
#include "../src/port/port.h"
#include <time.h>
#include <ucontext.h>
#include <sys/syscall.h>
#include <unistd.h>

enum { STACK = 28, WORDS = 4 + STACK, MAX = 260000 };
static uint32_t (*prof)[WORDS], prof_n, prof_from; static char prof_file[300]; static timer_t prof_timer;
static void prof_sample(int sig, siginfo_t *si, void *ctx)
{
    (void)sig; (void)si; uint32_t f = (uint32_t)(port_machine.time / 547847); if (f < prof_from || prof_n == MAX) return;
    const mcontext_t *m = &((ucontext_t *)ctx)->uc_mcontext; uint32_t *w = prof[prof_n++];
    w[0] = f; w[1] = (uint32_t)m->arm_pc; w[2] = (uint32_t)m->arm_lr; w[3] = (uint32_t)m->arm_sp; memcpy(w + 4, (const void *)m->arm_sp, STACK * 4);
}
__attribute__((constructor)) static void prof_start(void)
{
    const char *e = getenv("PROFILE"), *q = e ? strrchr(e, ':') : 0; if (!q || q - e >= (int)sizeof prof_file) return;
    memcpy(prof_file, e, (size_t)(q - e)); prof_from = (uint32_t)atoi(q + 1); prof = calloc(MAX, sizeof *prof);
    struct sigaction sa = { .sa_sigaction = prof_sample, .sa_flags = SA_SIGINFO | SA_RESTART }; sigaction(SIGPROF, &sa, 0);
    struct sigevent ev = { .sigev_notify = SIGEV_THREAD_ID, .sigev_signo = SIGPROF }; ev._sigev_un._tid = (pid_t)syscall(SYS_gettid);
    struct itimerspec t = { { 0, 250000 }, { 0, 250000 } };
    if (timer_create(CLOCK_MONOTONIC, &ev, &prof_timer) || timer_settime(prof_timer, 0, &t, 0)) perror("profile");
}
__attribute__((destructor)) static void prof_end(void)
{
    if (!prof) return;
    timer_delete(prof_timer); FILE *f = fopen(prof_file, "wb"); if (!f) { perror(prof_file); return; }
    uint32_t bytes = (uint32_t)((cp - code) * 4), h[8] = { 0x464f5250, prof_n, WORDS, nblocks - 1, bytes, (uint32_t)(uintptr_t)code, 0, 0 };
    fwrite(h, 4, 8, f); fwrite(prof, sizeof *prof, prof_n, f);
    for (uint32_t k = 1; k < nblocks; k++) { uint32_t b[3] = { blocks[k].pc, (uint32_t)(uintptr_t)blocks[k].entry, k + 1 < nblocks ? (uint32_t)(uintptr_t)blocks[k + 1].entry : (uint32_t)(uintptr_t)cp }; fwrite(b, 4, 3, f); }
    fwrite(code, 1, bytes, f); fclose(f); fprintf(stderr, "profile: %u samples, %u flushes, %u page faults\n", prof_n, dyn_stats.flushes, dyn_stats.page_faults);
}
