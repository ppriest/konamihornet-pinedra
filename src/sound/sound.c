// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "sound.h"
#include "board.h"
#include "resample.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { MS = BOARD_HZ / 1000, STEP = 4 * MS, RING = 1024, BYTES_MS = 192, SPACE = 2 * MS, LOOK = 16 };
typedef struct { int64_t t; uint8_t reg, v; } entry;
static entry ring[RING]; static atomic_uint head, tail, replies; static _Atomic int64_t emu; static atomic_int quit;
static pthread_t thread; static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static sound_stats st, given; static atomic_uint lost;     // given: under the lock
static int fd = -1, target; static resampler rs; static int16_t last[2];
static int64_t offset, seen_t, seen_tick, least; static int turns;

static int64_t clock_ns(clockid_t c) { struct timespec t; clock_gettime(c, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void nap(int64_t ns) { struct timespec t = {ns / 1000000000, ns % 1000000000}; nanosleep(&t, 0); }

void sound_write(int64_t t, int reg, uint8_t v)
{
    unsigned h = atomic_load_explicit(&head, memory_order_relaxed);
    if (h - atomic_load_explicit(&tail, memory_order_acquire) == RING) { atomic_fetch_add(&lost, 1); return; }
    ring[h % RING] = (entry){t, reg, v}; atomic_store_explicit(&head, h + 1, memory_order_release);
}
void sound_time(int64_t t) { atomic_store_explicit(&emu, t, memory_order_release); }
uint8_t sound_read(int reg) { return reg < 2 ? atomic_load_explicit(&replies, memory_order_acquire) >> 8 * reg : 0; }

// The board runs at the pace of the audio, the machine at its own, a frame at once. offset puts the machine's time on
// the board's clock: far enough behind that a step never passes what the machine has done, and no further than needed
static void follow(int64_t end)
{
    int64_t ahead = atomic_load_explicit(&emu, memory_order_acquire) + offset - end;
    if (ahead < 0) { offset -= ahead; ahead = 0; }
    if (ahead < least) least = ahead;
    if (ahead > st.ahead) st.ahead = ahead;
    if (++turns == 128) {                       // half a second
        if (least > 50 * MS) offset -= least; else if (least > MS) offset -= MS;
        turns = 0; least = INT64_MAX;
    }
}
static int step(int16_t *out)
{
    int64_t end = board_time() + STEP; follow(end);
    unsigned t = atomic_load_explicit(&tail, memory_order_relaxed), h = atomic_load_explicit(&head, memory_order_acquire); int n;
    for (; t != h; t++) {
        entry e = ring[t % RING]; int64_t at = e.t + offset, gap = e.t - seen_t, now = board_time();
        // the mailbox holds one command: writes keep the distance they had
        if (gap > SPACE || gap < 0) gap = SPACE;
        if (at < seen_tick + gap) at = seen_tick + gap;
        if (at >= end) break;
        if (at < now) { st.late += at < now - MS; at = now; }
        board_run(at); if (e.reg == 8) board_sndres(e.v >> 7); else board_host_write(e.reg, e.v);
        seen_t = e.t; seen_tick = at;
    }
    atomic_store_explicit(&tail, t, memory_order_release);
    board_run(end); atomic_store_explicit(&replies, board_host_read(0) | board_host_read(1) << 8, memory_order_release);
    const int32_t *s = board_take(&n, 1); n = rs_run(&rs, s, n, out); if (n) memcpy(last, out + 2 * n - 2, 4);
    return n;
}

// bytes the core has still to play, as the kernel's driver reports them; -1: no answer
static int queued(void)
{
    char m[96]; const char *p; int f = open("/dev/MrAudio", O_RDONLY | O_CLOEXEC); if (f < 0) return -1;
    ssize_t n = read(f, m, sizeof m - 1); close(f); if (n <= 0) return -1;
    m[n] = 0; p = strstr(m, "len:"); return p ? atoi(p + 4) : -1;
}
static void put(const int16_t *s, int frames)
{
    const char *p = (const char *)s; size_t left = frames * 4;
    while (fd >= 0 && left) { ssize_t n = write(fd, p, left); if (n < 0 && errno == EINTR) continue; if (n <= 0) { close(fd); fd = -1; } else p += n, left -= n; }
}
static const sound_stats none = {.queue_min = 1 << 30};
static void add(sound_stats *a, const sound_stats *b)
{
    a->steps += b->steps; a->dry += b->dry; a->late += b->late; if (b->output >= 0) a->output = b->output; a->cpu += b->cpu;
    if (b->queue_min < a->queue_min) a->queue_min = b->queue_min;
    if (b->worst > a->worst) a->worst = b->worst;
    if (b->ahead > a->ahead) a->ahead = b->ahead;
}
// The clock paces the steps: due is when the queue will be down to the target. Asking the driver costs CPU, so the
// true level puts due right only every LOOK steps
static void *run(void *a)
{
    static int16_t out[2 * 2048]; const int64_t full = target * 1000000LL / BYTES_MS; int64_t due; int was = -1, wrote = 0; (void)a;
    memset(out, 0, sizeof out); put(out, target / 4); due = clock_ns(CLOCK_MONOTONIC); nap(2000000);    // a core that has played nothing skips to the first write it sees
    for (unsigned turn = 0; !atomic_load(&quit); turn++) {
        int64_t c = clock_ns(CLOCK_THREAD_CPUTIME_ID), t = clock_ns(CLOCK_MONOTONIC), s; int n;
        if (turn % LOOK == 0) {
            int q = fd < 0 ? -1 : queued(); t = clock_ns(CLOCK_MONOTONIC);
            // a queue that has only grown is not being played: the clock alone then
            st.output = q >= 0 && (was < 0 || q < was + wrote);
            if (st.output) { int64_t over = (q - target) * 1000000LL / BYTES_MS; due = t + (over < full ? over : full); }
            was = q; wrote = 0;
        } else st.output = -1;
        if (due > t) nap(due - t);
        s = clock_ns(CLOCK_MONOTONIC); int left = (int)((full - (s - due)) / 1000);
        if (left <= 0) { left = 0; st.dry++; due = s - full; }
        if (left < st.queue_min) st.queue_min = left;
        n = step(out); put(out, n); wrote += n * 4; due += n * 1000000000LL / 48000;
        s = clock_ns(CLOCK_MONOTONIC) - s; if (s > st.worst) st.worst = s;
        st.steps++; st.cpu += clock_ns(CLOCK_THREAD_CPUTIME_ID) - c;
        pthread_mutex_lock(&lock); add(&given, &st); pthread_mutex_unlock(&lock); st = none;
    }
    // the core holds the last sample
    for (int i = 0; i < 240; i++) { out[2 * i] = last[0] * (239 - i) / 240; out[2 * i + 1] = last[1] * (239 - i) / 240; }
    put(out, 240); return 0;
}

void sound_get(sound_stats *s)
{
    pthread_mutex_lock(&lock); *s = given; given = none; pthread_mutex_unlock(&lock); s->lost = atomic_exchange(&lost, 0);
}
int sound_start(int64_t t, int cpu, int priority, int queue_us)
{
    pthread_attr_t a; struct sched_param p = {.sched_priority = priority}; int e;
    atomic_store(&quit, 0); atomic_store(&head, 0); atomic_store(&tail, 0); atomic_store(&emu, t); atomic_store(&replies, board_host_read(0) | board_host_read(1) << 8);
    offset = board_time() - t; seen_t = t; seen_tick = board_time(); least = INT64_MAX; turns = 0; st = given = none; target = queue_us * BYTES_MS / 1000;
    rs_init(&rs); if ((fd = open("/dev/MrAudio", O_WRONLY | O_CLOEXEC)) < 0) perror("/dev/MrAudio");
    pthread_attr_init(&a);
    if (cpu >= 0) { cpu_set_t c; CPU_ZERO(&c); CPU_SET(cpu, &c); pthread_attr_setaffinity_np(&a, sizeof c, &c); }
    if (priority) { pthread_attr_setinheritsched(&a, PTHREAD_EXPLICIT_SCHED); pthread_attr_setschedpolicy(&a, SCHED_FIFO); pthread_attr_setschedparam(&a, &p); }
    e = pthread_create(&thread, &a, run, 0); pthread_attr_destroy(&a);
    if (e) { fprintf(stderr, "sound: no thread: %s\n", strerror(e)); if (fd >= 0) close(fd); fd = -1; }
    return !e;
}
void sound_stop(void) { atomic_store(&quit, 1); pthread_join(thread, 0); if (fd >= 0) close(fd); fd = -1; }
