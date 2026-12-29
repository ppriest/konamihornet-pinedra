// SPDX-License-Identifier: GPL-3.0-or-later
// On the MiSTer, beside the running port: when, after each of the core's vblanks, the picture shown until then is cleared for the next one.
// The game's swap command is immediate, so a clear once the scan-out has begun is seen on the screen.
//   swap_times <seconds> <file>        CPU 1. A line for each vblank: its count, ms until 3/4 of them are cleared (-1: not seen), lit pixels watched,
// ms at each change of the buffer shown (0: seen with the vblank; none from a core that takes it once a frame). The picture starts 1.32 ms after the vblank.
// The swap comes before the clear is seen by the clear's time to there, 0.6 to 1.2 ms
#define _GNU_SOURCE
#include <fcntl.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum { FB = 0x3F400000, N = 24 };
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
int main(int c, char **v)
{
    if (c < 3) return 2;
    int fd = open("/dev/mem", O_RDONLY | O_SYNC); if (fd < 0) { perror("/dev/mem"); return 1; }
    volatile uint32_t *d = mmap(0, 0x4000, PROT_READ, MAP_SHARED, fd, 0x31000000), *fb = mmap(0, 0x200000, PROT_READ, MAP_SHARED, fd, FB);
    FILE *f = fopen(v[2], "w"); if (d == MAP_FAILED || fb == MAP_FAILED || !f) { perror(v[2]); return 1; }
    cpu_set_t s; CPU_ZERO(&s); CPU_SET(1, &s); sched_setaffinity(0, sizeof s, &s);
    struct sched_param p = { .sched_priority = 5 }; sched_setscheduler(0, SCHED_FIFO, &p);
    double end = ms() + atof(v[1]) * 1e3; uint32_t was = d[0x2008 / 4] & 0xffff, last = d[0x200c / 4];    // the count: the core may write the word again when the buffer changes
    while (ms() < end) {
        uint32_t x; while ((x = d[0x2008 / 4] & 0xffff) == was && ms() < end) usleep(100);
        double t0 = ms(), at = -1, when[8]; was = x; uint32_t a = d[0x200c / 4], w[N]; int n = 0, k = 0;
        if (a < FB || a > FB + 0x1a0000) continue;
        if (a != last) when[k++] = 0;
        last = a;
        for (uint32_t i = 0; i < 100 && n < N; i++) { uint32_t o = (a - FB) / 4 + (i * 7919u * 13u) % 0x18000; if (fb[o] & 0xffff && fb[o] >> 16) w[n++] = o; }
        for (;;) {
            uint32_t b = d[0x200c / 4]; if ((d[0x2008 / 4] & 0xffff) != was || ms() >= end) break;    // the next vblank's word may be in b
            if (b != last) { last = b; if (k < 8) when[k++] = ms() - t0; }
            if (at < 0 && n) { int lit = 0; for (int i = 0; i < n; i++) lit += fb[w[i]] != 0; if (lit * 4 < n) at = ms() - t0; }
            usleep(100);
        }
        fprintf(f, "%u %.2f %d", x, at, n);
        for (int i = 0; i < k; i++) fprintf(f, " %.2f", when[i]);
        fputc('\n', f);
    }
    fclose(f); return 0;
}
