// SPDX-License-Identifier: GPL-3.0-or-later
// Speed on the board:  time_dyn [-i] <cpu> <fifo priority, or 0: nice -10> <roms> <seconds a window> <window>...
// Replays each window over and over. Devices are stubs: reads give MAME's values in order, writes go to a buffer, so bus
// time is not in the figures. "work" leaves out the time in the frame wait and its polling (work.bin). -i: interpreter too.
#define _GNU_SOURCE
#include "replay.h"
#include "../src/ppc/dynarec.h"
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

enum { FRAME = 32000000 / 60, SLICE = 2000, MAX_SEG = 200000 };
static double clk(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }
static double now(void) { return clk(CLOCK_MONOTONIC); }
static double cpu(void) { return clk(CLOCK_THREAD_CPUTIME_ID); }
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }

static uint32_t *reads, nreads, read_at; static uint8_t shared[0x40000];
static uint32_t quick_read(ppc_t *s, uint32_t a, uint32_t mask) { (void)s; (void)a; (void)mask; return read_at < nreads ? reads[read_at++] : 0; }
static void quick_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask) {
    if (a == 0x7d010004 && (mask & 0xff) && (v & 0x40)) ppc_set_ext(s, 0, 0);
    uint32_t *p = (uint32_t *)(void *)(shared + (a & 0x3fffc)); *p = (*p & ~mask) | (v & mask);
}

static uint16_t *work; static uint32_t nwork;
static struct { double t[MAX_SEG]; int n; } whole, busy;

// one pass, whole frames into `whole` or, cut into slices, their work into `busy`
static bool pass(replay_t *r, uint32_t total, bool dyn, bool slices) {
    read_at = 0;                                        // the caller has rewound it
    uint32_t at = 0, frame_end = FRAME; double t = now(), sum = 0;
    for (uint32_t k = 0; at < total;) {
        uint32_t stop = k < r->nirq ? r->irq[k].at : total, from = at;
        if (stop > frame_end) stop = frame_end;
        if (slices && stop > (at / SLICE + 1) * SLICE) stop = (at / SLICE + 1) * SLICE;
        if (dyn) dyn_run(&r->cpu, (int32_t)(stop - at)); else for (uint32_t i = at; i < stop; i++) ppc_step(&r->cpu);
        at = stop;
        if (slices) { double u = now(); if (from / SLICE < nwork) sum += (u - t) * work[from / SLICE] / SLICE; t = u; }
        if (at == frame_end) {
            double u = now(); frame_end += FRAME;
            if (slices) { if (busy.n < MAX_SEG) busy.t[busy.n++] = sum; sum = 0; } else if (whole.n < MAX_SEG) whole.t[whole.n++] = u - t;
            t = u;
        }
        if (k < r->nirq && at == r->irq[k].at) { if (!replay_raise(r, r->irq[k++].vec)) return false; if (slices) t = now(); }
    }
    return true;
}
static double pct(const double *t, int n, double p) { return n ? t[(int)(p * (n - 1))] * 1e3 : 0; }

int main(int argc, char **argv) {
    bool interp = argc > 1 && !strcmp(argv[1], "-i"); if (interp) { argc--; argv++; }
    if (argc < 6) return 2;
    int core = atoi(argv[1]), prio = atoi(argv[2]); double secs = atof(argv[4]);
    cpu_set_t set; CPU_ZERO(&set); CPU_SET(core, &set);
    if (sched_setaffinity(0, sizeof set, &set)) perror("affinity");
    struct sched_param sp = { .sched_priority = prio };
    if (prio ? sched_setscheduler(0, SCHED_FIFO, &sp) : setpriority(PRIO_PROCESS, 0, -10)) perror("priority");
    alarm(120);                                         // a real-time loop would lock the core
    uint8_t *ram = dyn_alloc_ram(); dyn_init();
    for (int w = 5; w < argc; w++) for (int dyn = interp ? 0 : 1; dyn < 2; dyn++) {
        static replay_t r; uint32_t total; long passes = 0; char p[512];
        dyn_reset(); replay_open(&r, argv[w], argv[3], ram);
        if (!replay_load_events(&r, argv[w], &total)) { fprintf(stderr, "%s: no events.bin\n", argv[w]); return 1; }
        reads = malloc((r.nio + 1) * 4); nreads = 0; for (uint32_t i = 0; i < r.nio; i++) if (r.io[i].rw == 'R') reads[nreads++] = r.io[i].data;
        r.start.io_read = quick_read; r.start.io_write = quick_write;
        snprintf(p, sizeof p, "%s/work.bin", argv[w]); FILE *f = fopen(p, "rb"); if (!f) { perror(p); return 1; }
        work = malloc((total / SLICE + 1) * 2); nwork = (uint32_t)fread(work, 2, total / SLICE + 1, f); fclose(f);
        whole.n = busy.n = 0;
        replay_rewind(&r); double cold = now(); if (!pass(&r, total, dyn, false)) { fprintf(stderr, "%s: replay failed\n", argv[w]); return 1; }
        cold = now() - cold; qsort(whole.t, (size_t)whole.n, sizeof(double), up); double worst_cold = pct(whole.t, whole.n, 1);
        whole.n = 0; double used = 0, burnt = 0;
        while (used < secs) {
            replay_rewind(&r); double a = now(), c = cpu(); if (!pass(&r, total, dyn, false)) return 1;
            used += now() - a; burnt += cpu() - c; passes++;
            replay_rewind(&r); if (!pass(&r, total, dyn, true)) return 1;
        }
        qsort(whole.t, (size_t)whole.n, sizeof(double), up); qsort(busy.t, (size_t)busy.n, sizeof(double), up);
        printf("%-13s %-7s %6.1f M/s wall %6.1f cpu | frame p50 %6.2f p95 %6.2f max %6.2f ms | work p50 %6.2f p95 %6.2f max %6.2f ms | first pass %6.1f M/s, worst frame %6.2f ms\n",
               argv[w], dyn ? "dynarec" : "interp", passes * (double)total / used / 1e6, passes * (double)total / burnt / 1e6,
               pct(whole.t, whole.n, .5), pct(whole.t, whole.n, .95), pct(whole.t, whole.n, 1),
               pct(busy.t, busy.n, .5), pct(busy.t, busy.n, .95), pct(busy.t, busy.n, 1), total / cold / 1e6, worst_cold * 1.0);
        fflush(stdout);
    }
    return 0;
}
