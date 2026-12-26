// SPDX-License-Identifier: GPL-3.0-or-later
// The port's sound, from a recording of the PPC's writes (tools/sound_log.py):
//   sound_play check <audiocpu.bin> <rfsnd.bin> <sndlog.txt> <to s>       hashes, to compare with sound_split's (its STEP=n too)
//   sound_play play <audiocpu.bin> <rfsnd.bin> <sndlog.txt> <from s> <to s> [queue ms] [priority]
//   sound_play device                                                     what a call to the audio driver costs
//   sound_play tone                                                       the resampler's error
// play: a machine that makes a frame's writes at once at the start of the frame, and every 97th frame 12 ms late.
#include "board.h"
#include "resample.h"
#include "sound.h"
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

typedef struct { int64_t t; int reg; uint8_t v; } event;
static event *ev; static int events;
static uint8_t *load(const char *p, size_t *n)
{
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); exit(2); }
    fseek(f, 0, SEEK_END); *n = ftell(f); rewind(f); uint8_t *b = malloc(*n + 64); if (fread(b, 1, *n, f) != *n) exit(2); fclose(f); return b;
}
static void read_log(const char *p)
{
    FILE *f = fopen(p, "r"); char l[256]; unsigned a, d, m; double us; int room = 0; if (!f) { perror(p); exit(2); }
    while (fgets(l, sizeof l, f)) if (sscanf(l, "PPC W %x %x %x %lf", &a, &d, &m, &us) == 4) {
        int k = 0; while (k < 4 && m != 0xffu << (24 - 8 * k)) k++;
        if (k == 4) continue;
        unsigned b = (a & 0x1ffff) + k, base = a & 0xffff0000; event e = {(int64_t)(us * 16), 0, d >> (24 - 8 * k)};
        if (base == 0x7d010000 && (b & 0xffff) == 4) e.reg = 8; else if (base == 0x7d030000) e.reg = b & 7; else continue;
        if (events == room) ev = realloc(ev, (room = room * 2 + 1024) * sizeof *ev);
        ev[events++] = e;
    }
    fclose(f);
}
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void until(int64_t t) { struct timespec s = {t / 1000000000, t % 1000000000}; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, 0); }
static void apply(const event *e) { if (e->reg == 8) board_sndres(e->v >> 7); else board_host_write(e->reg, e->v); }
static void tone(void)
{
    static int32_t in[2 * 1000]; static int16_t out[2 * 1100]; static resampler r; const double pi = 3.14159265358979;
    for (int hz = 100; hz <= 20000; hz = hz < 1000 ? 1000 : hz + (hz < 16000 ? 5000 : 2000)) {
        // the parts of the output in and against phase with the tone, and what is left
        double s = 0, c = 0, e = 0, all = 0; int64_t at = 0, k = 0; static double got[96000]; rs_init(&r);
        while (k < 48000) { for (int i = 0; i < 100; i++, at++) in[2 * i] = in[2 * i + 1] = (int)lrint(20000 * sin(2 * pi * hz * at / 44100)); int n = rs_run(&r, in, 100, out); for (int i = 0; i < n; i++) got[k++] = out[2 * i]; }
        for (int i = 480; i < 48480 - 480; i++) { s += got[i] * sin(2 * pi * hz * i / 48000); c += got[i] * cos(2 * pi * hz * i / 48000); }
        s /= 47520 / 2.0; c /= 47520 / 2.0;
        for (int i = 480; i < 48000; i++) { double w = s * sin(2 * pi * hz * i / 48000) + c * cos(2 * pi * hz * i / 48000); e += (got[i] - w) * (got[i] - w); all += w * w; }
        printf("%5d Hz: level %+.2f dB, everything else %.0f dB, delay %.2f samples\n", hz, 20 * log10(sqrt(s * s + c * c) / 20000), 10 * log10(e / all), atan2(-c, s) / (2 * pi * hz) * 48000);
    }
}

static int64_t cpu_now(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void device(void)
{
    static int16_t quiet[2 * 192]; char m[96]; int64_t r = 0, w = 0, t; int o = open("/dev/MrAudio", O_WRONLY);
    for (int i = 0; i < 500; i++) {
        t = cpu_now(); int f = open("/dev/MrAudio", O_RDONLY); if (f < 0 || read(f, m, sizeof m) <= 0) return; close(f); r += cpu_now() - t;
        t = cpu_now(); if (write(o, quiet, sizeof quiet) <= 0) return; w += cpu_now() - t; until(now() + 4000000);
    }
    close(o); printf("a reading of the queue: %.0f us, a write of 4 ms: %.0f us\n", r / 5e5, w / 5e5);
}

int main(int c, char **v)
{
    if (c > 1 && !strcmp(v[1], "device")) { device(); return 0; }
    if (c > 1 && !strcmp(v[1], "tone")) { tone(); return 0; }
    if (c < 6) return 2;
    size_t np, ns; uint8_t *prog = load(v[2], &np), *smp = load(v[3], &ns); read_log(v[4]); int e = 0, n; double from = atof(v[5]);
    if (!board_init(prog, smp, ns)) return 3;
    if (!strcmp(v[1], "check")) {
        const int64_t step = 16000 * (getenv("STEP") ? atoi(getenv("STEP")) : 1); long long sum = 0;
        for (int64_t t = step; t < (int64_t)(from * 16e6); t += step) {
            for (; e < events && ev[e].t < t; e++) { board_run(ev[e].t); apply(&ev[e]); }
            board_run(t); const int32_t *s = board_take(&n, getenv("ALL") != 0); for (int i = 0; i < 2 * n; i++) sum = sum * 31 + s[i];
        }
        printf("output %016llx, %d commands\n", sum, e); return 0;
    }
    if (c < 7) return 2;
    mlockall(MCL_CURRENT);
    const int64_t start = (int64_t)(from * 16e6), end = (int64_t)(atof(v[6]) * 16e6), frame = 16000000 * 100LL / 5752;
    for (int64_t t = 0; t < start;) { t += 16000; for (; e < events && ev[e].t < t; e++) { board_run(ev[e].t); apply(&ev[e]); } board_run(t); board_take(&n, 1); }
    if (!sound_start(start, 1, c > 8 ? atoi(v[8]) : 20, (c > 7 ? atoi(v[7]) : 24) * 1000)) return 4;
    int64_t t0 = now(), told = start; sound_stats s, a = {0}; int k = 0, lo = 1 << 30;
    for (int64_t t = start; t < end; t += frame, k++) {
        until(t0 + (t - start) * 125 / 2 + (k % 97 == 96 ? 12000000 : 0));
        for (; e < events && ev[e].t < t + frame; e++) sound_write(ev[e].t, ev[e].reg, ev[e].v);
        sound_time(t + frame); sound_read(0);
        if (t + frame - told < 160000000 && t + frame < end) continue;
        double span = (t + frame - told) / 16e6; told = t + frame; sound_get(&s);
        printf("%3.0f s: %s, CPU %.1f%%, worst step %.2f ms, queue at least %.1f ms, machine ahead up to %.1f ms, dry %u, late %u, lost %u\n", t / 16e6, s.output ? "playing" : "no output",
            s.cpu / (span * 1e9) * 100, s.worst / 1e6, s.queue_min / 1e3, s.ahead / 16e3, s.dry, s.late, s.lost); fflush(stdout);
        a.dry += s.dry; a.late += s.late; a.lost += s.lost; if (s.output && s.queue_min < lo) lo = s.queue_min;
    }
    sound_stop(); printf("in all: dry %u, late %u, lost %u, least queued %.1f ms\n", a.dry, a.late, a.lost, lo / 1e3);
}
