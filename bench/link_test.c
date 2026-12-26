// SPDX-License-Identifier: GPL-3.0-or-later
// The link to the core (src/host/link.h), with the core loaded and no game:
//   link_test model <seeds>            on a PC: the sender against a model of the core
//   link_test data <seconds>           random writes to shared RAM in both banks, read back
//   link_test rate                     how fast data goes over, and what a read and a COMM write take
//   link_test time <seconds> <file> [hogs]     vblank to commands executed, a line a frame in the file. hogs: threads that
//                                      copy memory on both CPUs
//   link_test hog <cpu>                one such thread by itself, until it is killed
#define _GNU_SOURCE
#include "core_model.h"
#include "link.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum { BANK = 0x4000, CPU = 0, PRIORITY = 10 };
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void until(int64_t t) { struct timespec s = {t / 1000000000, t % 1000000000}; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, 0); }
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static uint32_t below(uint32_t n) { return rnd() % n; }

// ---- random writes, read back ----
static uint32_t ram[2][BANK], bank;
static bool data_round(uint32_t *words, uint32_t *flips)
{
    uint32_t *out = link_store(LINK_DATA), used = 0, asked = 0; static uint32_t want[0x10000]; int ops = 1 + (int)below(60);
    for (int i = 0; i < ops; i++) {
        uint32_t o = below(BANK), n = 1 + below(below(4) ? 40 : 3000); if (n > BANK - o) n = BANK - o;
        switch (below(8)) {
        case 0: case 1: case 2: {
            if (used + n > 0x40000) break;
            for (uint32_t k = 0; k < n; k++) out[used + k] = ram[bank][o + k] = rnd();
            link_copy(LINK_SHRAM, o * 4, LINK_DATA + used * 4, n); used = (used + n + 1) & ~1u; *words += n; break; }
        case 3: case 4: case 5: {
            unsigned be = 1 + below(15); uint32_t v = rnd(), m = 0; for (int b = 0; b < 4; b++) if (be >> b & 1) m |= 0xffu << 8 * b;
            ram[bank][o] = (ram[bank][o] & ~m) | (v & m); link_write(LINK_SHRAM, be, o * 4, v); ++*words; break; }
        case 6: bank = below(2); link_write(LINK_COMM, 8, 0, bank << 24); ++*flips; break;
        default:
            if (asked + n > 0x10000) break;
            link_read(o * 4, LINK_BACK + asked * 4, n); memcpy(want + asked, ram[bank] + o, n * 4); asked = (asked + n + 1) & ~1u;
            if (n & 1) want[asked - 1] = 0;         // the odd word's other half is written as 0 or left alone
        }
        if (!below(6)) link_send();
    }
    uint32_t f = link_fence(); link_send();
    if (!link_wait(f, 1000)) { printf("fence %u not written: status %08x %08x, head %08x\n", f, *link_ctrl(0x1c), *link_ctrl(0x18), *link_ctrl(0x38)); return false; }
    uint32_t *back = link_store(LINK_BACK);
    for (uint32_t k = 0; k < asked; k++) if (back[k] != want[k] && want[k]) { printf("read-back word %u: %08x, not %08x\n", k, back[k], want[k]); return false; }
    return true;
}
static bool data_start(void)
{
    uint32_t *out = link_store(LINK_DATA); bank = 0;
    for (uint32_t k = 0; k < 2 * BANK; k++) out[k] = ram[k / BANK][k % BANK] = rnd();
    link_copy(LINK_SHRAM, 0, LINK_DATA, BANK); link_write(LINK_COMM, 8, 0, 1u << 24);
    link_copy(LINK_SHRAM, 0, LINK_DATA + BANK * 4, BANK); link_write(LINK_COMM, 8, 0, 0);
    uint32_t f = link_fence(); link_send(); return link_wait(f, 1000);
}

// ---- speeds ----
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *what, double *v, int n)
{
    qsort(v, (size_t)n, sizeof *v, up);
    #define P(q) v[(int)((q) * (n - 1) + 0.5)]
    printf("%-34s p50 %7.1f  p99 %7.1f  p99.9 %7.1f  max %7.1f us\n", what, P(0.5), P(0.99), P(0.999), v[n - 1]);
}
static bool spin(uint32_t f) { for (int64_t t = now(); !link_done(f);) if (now() - t > 1000000000) return false; return true; }
static uint32_t scene[0x10000];
static void rate(void)
{
    static double v[4][2000]; int64_t t, u;
    for (int i = 0; i < 2000; i++) {
        t = now(); uint32_t f = link_fence(); link_send(); if (!spin(f)) return; v[0][i] = (now() - t) / 1e3;
        t = now(); link_read(4, LINK_BACK, 1); f = link_fence(); link_send(); if (!spin(f)) return; v[1][i] = (now() - t) / 1e3;
        uint16_t c = (uint16_t)(link_status() >> 48); t = now(); link_write(LINK_COMM, 8, 0, 0); link_send();
        while ((uint16_t)(link_status() >> 48) == c) if (now() - t > 1000000000) return;
        v[2][i] = (now() - t) / 1e3;
        t = now(); link_send(); v[3][i] = (now() - t) / 1e3; until(now() + 50000 + below(16000));
    }
    show("empty ring to fence", v[0], 2000); show("one-word READ", v[1], 2000); show("COMM write to its status", v[2], 2000); show("flush and tail alone", v[3], 2000);
    for (int target = 0; target < 4; target += 3) {
        static double put[100], take[100]; uint32_t n = target ? 0x8000 : BANK;
        for (int i = 0; i < 100; i++) {
            t = now(); memcpy(link_store(LINK_DATA), scene, n * 4); link_copy(target, 0, LINK_DATA, n); uint32_t f = link_fence(); link_send(); u = now();
            if (!spin(f)) return;
            put[i] = u - t; take[i] = now() - u;
        }
        qsort(put, 100, sizeof *put, up); qsort(take, 100, sizeof *take, up);
        printf("%s: ARM %.0f MB/s, core %.0f MB/s\n", target ? "tilemap RAM" : "shared RAM", n * 4 / (put[50] / 1e3), n * 4 / (take[50] / 1e3));
    }
}

// ---- vblank to commands executed ----
static void pin(int cpu) { cpu_set_t s; CPU_ZERO(&s); CPU_SET(cpu, &s); if (sched_setaffinity(0, sizeof s, &s)) perror("affinity"); }
static void *hog(void *p)
{
    enum { N = 4 << 20 }; pin((int)(intptr_t)p); uint8_t *b = malloc(2 * N); memset(b, 1, 2 * N);
    for (;;) { memcpy(b, b + N, N); memcpy(b + N, b, N); }
    return NULL;
}
typedef struct { int64_t woke, plan, seen, sent, done, full; uint16_t count; } frame;
static bool timing(int secs, const char *path, int hogs)
{
    int room = secs * 70, n = 0; frame *f = calloc((size_t)room, sizeof *f); if (!f) return false;
    for (int i = 0; i < hogs; i++) { pthread_t t; pthread_create(&t, NULL, hog, (void *)(intptr_t)(i & 1)); }
    struct sched_param sp = {.sched_priority = PRIORITY}; pin(CPU); mlockall(MCL_CURRENT);
    if (sched_setscheduler(0, SCHED_FIFO, &sp)) perror("FIFO");
    uint16_t c = link_vblanks(); while (link_vblanks() == c) ;
    int64_t from = now(), last = from, period; c = link_vblanks();
    for (int i = 0; i < 30; i++) { while (link_vblanks() == c) if (now() - last > 1000000000) { printf("no vblanks\n"); return false; } c = link_vblanks(); last = now(); }
    period = (last - from) / 30; printf("vblank every %.1f us (%.3f Hz)\n", period / 1e3, 1e9 / period); fflush(stdout);
    for (int64_t end = now() + secs * 1000000000LL; now() < end && n < room;) {
        frame *x = &f[n++]; x->plan = last + period - 300000; until(x->plan); x->woke = now();
        while ((x->count = link_vblanks()) == c) if (now() - x->woke > 1000000000) { printf("the vblanks stopped\n"); return false; }
        x->seen = now(); c = x->count;
        // a frame's first writes: the bank flip, then a few registers' worth
        link_write(LINK_COMM, 8, 0, (uint32_t)(c & 1) << 24); for (int i = 0; i < 16; i++) link_write(LINK_SHRAM, 15, 4u * (unsigned)i, c);
        uint32_t z = link_fence(); link_send(); x->sent = now();
        if (!spin(z)) { printf("fence not written\n"); return false; }
        x->done = now();
        // the frame's data: 192 KB of scene, 61 KB of tilemap
        memcpy(link_store(LINK_DATA + (n & 3) * 0x100000u), scene, 0x3f400);
        for (uint32_t i = 0; i < 3; i++) link_copy(LINK_SHRAM, 0, LINK_DATA + (n & 3) * 0x100000u + i * 0x10000, BANK);
        link_copy(LINK_TILE, 0, LINK_DATA + (n & 3) * 0x100000u + 0x30000, 0x3d00); z = link_fence(); link_send();
        if (!link_wait(z, 100)) { printf("the scene's fence not written\n"); return false; }
        x->full = now();
        // seen late, the next one is counted from where it should have been
        last = x->seen - last > period * 3 / 2 || x->seen < last + period + 20000 ? x->seen : last + period;
    }
    FILE *o = fopen(path, "w"); if (!o) { perror(path); return false; }
    for (int i = 0; i < n; i++) fprintf(o, "%u %lld %lld %lld %lld %lld %lld\n", f[i].count, (long long)f[i].plan, (long long)f[i].woke, (long long)f[i].seen, (long long)f[i].sent, (long long)f[i].done, (long long)f[i].full);
    fclose(o); printf("%d frames in %s\n", n, path); return true;
}

int main(int c, char **v)
{
    if (c < 2) return 2;
    if (!strcmp(v[1], "model")) {
        uint8_t *window = model_open(); uint32_t words = 0, flips = 0;
        for (int s = 1; s <= (c > 2 ? atoi(v[2]) : 20); s++) {
            seed = (uint32_t)s * 2654435761u; if (!link_attach(window, s & 1 ? 64 : 4096, model_step) || !data_start()) return 1;
            for (int i = 0; i < 300; i++) if (!data_round(&words, &flips)) { printf("seed %d, round %d\n", s, i); return 1; }
        }
        printf("model: %u words, %u bank flips, %u times round the ring, %u NOPs: all as written\n", words, flips, model.wraps, model.nops); return 0;
    }
    if (!strcmp(v[1], "hog")) hog((void *)(intptr_t)(c > 2 ? atoi(v[2]) : 0));
    pin(CPU); if (!link_open(!strcmp(v[1], "data") ? 4096 : 0x40000)) return 1;
    uint32_t *x = (uint32_t *)link_ctrl(0x58), *y = (uint32_t *)link_ctrl(0xc0);
    printf("core %u.%u.%u, interface level %u, its own level %u, options %08x%08x\n", x[1] & 0xffff, x[0] >> 16, x[0] & 0xffff, y[0] & 0xffff, y[0] >> 16, *link_ctrl(0x2014), *link_ctrl(0x2010));
    bool ok = true;
    if (!strcmp(v[1], "data") && c > 2) {
        uint32_t words = 0, flips = 0, rounds = 0, sessions = 1; int64_t end = now() + atoi(v[2]) * 1000000000LL; seed = (uint32_t)now() | 1; ok = data_start();
        for (; ok && now() < end; rounds++) { if (rounds % 500 == 499) { ok = link_session() && data_start(); sessions++; if (!ok) break; } ok = data_round(&words, &flips); }
        printf("%u rounds, %u sessions, %u words, %u bank flips: %s\n", rounds, sessions, words, flips, ok ? "all as written" : "FAILED");
    } else if (!strcmp(v[1], "rate")) rate();
    else if (!strcmp(v[1], "time") && c > 3) ok = timing(atoi(v[2]), v[3], c > 4 ? atoi(v[4]) : 0);
    printf("commands %u, unknown command %s\n", *link_ctrl(0x18), *link_ctrl(0x1c) & 2 ? "YES" : "no"); link_close(); return !ok;
}
