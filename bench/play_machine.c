// SPDX-License-Identifier: GPL-3.0-or-later
// The whole PPC side with the sound board and the sender, the SHARC's answers and the inputs replayed (tools/machine_replay.py):
//   play_machine check <recording folder> <roms> <sound roms> [frames]          the writes against MAME's; the ring runs into a model of the core
//   play_machine time <recording folder> <roms> <sound roms> <cpu> <priority> [frames] [file]      what each frame takes, a line each in the file
// Nothing is put right on the way, as in the port. On the ARM the recompiler runs it,
// elsewhere, or with INTERP=1, the interpreter. CHIP=file: the sound program's writes, for tools/chip_compare.py.
// WRITES=file: the graphics board's, four words each: address, mask, data, time in 16 clocks.
#define _GNU_SOURCE
#include "../src/host/cg.h"
#include "../src/host/link.h"
#include "../src/machine/machine.h"
#include "../src/sound/board.h"
#include "../src/sound/pcm.h"
#include "core_model.h"
#ifdef __arm__
#include "../src/ppc/dynarec.h"
#endif
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct { int64_t t; uint32_t in, z; } frame_rec;
typedef struct { uint32_t key, t16, word, data; } event_rec;
static const frame_rec *frames; static const event_rec *ev; static const uint64_t *sums[7]; static uint32_t nev, nframes, total[7], step[7], e;
static machine_t m; static bool check, bad; static uint32_t shared[2][0x4000], bank, comm; static int frame;
static int64_t sound_ns, link_ns;
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }

static const void *load(const char *dir, const char *name, size_t *len)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); int f = open(p, O_RDONLY); struct stat st;
    if (f < 0 || fstat(f, &st)) { perror(p); exit(2); }
    void *b = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE | MAP_POPULATE, f, 0); close(f); if (len) *len = (size_t)st.st_size;
    if (b == MAP_FAILED) { perror(p); exit(2); }
    return b;
}

// ---- the PPC's writes: a sum for each receiver, as their order between receivers may differ from MAME's ----
static const char *const names[7] = { "graphics", "sound", "NVRAM, serial and others", "scroll", "watchdog", "interrupt", "LED" };
static uint32_t count[7]; static uint64_t sum[7]; static void (*io_write)(ppc_t *, uint32_t, uint32_t, uint32_t);
static void on_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    uint32_t top = a >> 24;
    if (top == 0x74 || top == 0x78 || top == 0x7d || a >> 4 == 0x4000000) {
        int q = a == 0x74000010 ? 3 : top == 0x74 || top == 0x78 ? 0 : a >> 16 == 0x7d03 || (a == 0x7d010004 && mask >> 24) ? 1 : a == 0x7d010004 && mask == 0xff00 ? 4 : a == 0x7d010004 && mask == 0xff ? 5 : a == 0x7d010000 ? 6 : 2; uint32_t n = ++count[q];
        static FILE *log; if (check && !log && getenv("WRITES")) log = fopen(getenv("WRITES"), "wb");
        if (log && q == 0) { uint32_t w[4] = { a, mask, v & mask, (uint32_t)(machine_now(&m) >> 4) }; fwrite(w, 4, 4, log); }
        if (check && !bad && n <= total[q]) {
            uint64_t h = (((uint64_t)a << 32 | (v & mask)) ^ mask * 0x9E3779B97F4A7C15ull) * (2ull * n + 1); h ^= h >> 29; sum[q] += h * 0xBF58476D1CE4E5B9ull;
            if (n % step[q] == 0 && sum[q] != sums[q][n / step[q] - 1]) { printf("DIFFERENT: the %s writes %u to %u, frame %d\n", names[q], n - step[q], n, frame); bad = true; }
        }
    }
    io_write(s, a, v, mask);
}

// ---- the graphics board ----
static uint64_t model_sum;
static void at_comm(unsigned en, uint32_t v)                // the shared RAM at every flip
{
    uint64_t h = v ^ (uint64_t)en << 32; const uint32_t *p = model.shared[0]; for (int i = 0; i < 0x8000; i++) h = h * 0x100000001B3ull + p[i];
    model_sum = model_sum * 31 + h;
}
// the core's end without the core: takes everything, writes the fences
static uint8_t *window; static uint32_t head, epoch; static uint16_t taken;
static void sink(void)
{
    #define W(a) ((volatile uint32_t *)(void *)(window + ((a) & 0xfffffff)))
    volatile uint32_t *c = W(LINK_CTRL); uint32_t tail = c[0x30 / 4], n = c[0x24 / 4];
    if (tail >> 20 != epoch) { epoch = tail >> 20; head = 0; taken = 0; c[0x8004 / 4] = 0; c[0x38 / 4] = 0; c[0x3c / 4] = epoch; return; }
    while (head != (tail & 0xfffff)) {
        volatile uint32_t *w = W(c[0x20 / 4]) + head; uint32_t op = w[0] >> 24;
        if (op == 5) *W(w[1]) = w[2]; else if (op == 0x81 && (w[0] >> 20 & 15) == LINK_COMM) c[0x8004 / 4] = (uint32_t)++taken << 16;
        head += op == 0 ? 1 : op == 5 || op == 0x81 ? 3 : 4; if (head == n) head = 0;
    }
    c[0x38 / 4] = head;
}
static void cg(machine_t *x, int target, unsigned en, uint32_t a, uint32_t v)
{
    (void)x;
    if (target == CG_SHRAM) { uint32_t k = (en & 8 ? 0xff000000 : 0) | (en & 4 ? 0xff0000 : 0) | (en & 2 ? 0xff00 : 0) | (en & 1 ? 0xff : 0), *w = &shared[bank][a >> 2]; *w = (*w & ~k) | (v & k); }
    if (target != CG_COMM && target != CG_REG) { cg_write(target, en, a, v); return; }
    int64_t t = check ? 0 : now(); cg_write(target, en, a, v); if (!check) link_ns += now() - t;
    if (target == CG_COMM && (en & 8)) bank = v >> 24 & 1;
}
// An answer comes no earlier than in MAME, and after the writes it followed there; a poll sees one new status at most
static void answers(bool poll)
{
    for (; e < nev && ev[e].key <= count[0] && (int64_t)ev[e].t16 * 16 <= machine_now(&m); e++) {
        uint32_t a = ev[e].word, v = ev[e].data;
        if (a >> 31) { if (!poll) return; comm = v; e++; return; }
        uint32_t *w = &shared[a >> 16 & 1][(a & 0x7fff) >> 1]; *w = a & 1 ? (*w & 0xffff0000) | (v & 0xffff) : (*w & 0xffff) | v << 16;
    }
}
// Polls close together with no write between them: the program waits, for an answer or for its next interrupt
static uint32_t cg_poll(machine_t *x)
{
    static int64_t last; static uint32_t writes, seen; static int same; uint32_t c = count[0] + count[1] + count[2], was = comm; answers(true);
    int64_t t = machine_now(x); same = comm == was && c == writes && t - last < 400 && seen == comm ? same + 1 : 0; writes = c; seen = comm;
    if (same >= 3) { int64_t to = e < nev && ev[e].key <= count[0] && (int64_t)ev[e].t16 * 16 > t ? (int64_t)ev[e].t16 * 16 : INT64_MAX; machine_skip(x, to); }
    last = machine_now(x); return comm;
}
static uint32_t cg_back(machine_t *x, uint32_t a) { (void)x; answers(false); return shared[bank][a >> 2]; }

// ---- the sound board ----
static uint64_t chip_writes; static FILE *chip_file;
void __real_pcm_write(pcm *, unsigned, uint16_t);
void __wrap_pcm_write(pcm *p, unsigned reg, uint16_t v)
{
    if (chip_file) { int64_t w[2] = { board_time(), (int64_t)reg << 17 | v }; fwrite(w, 8, 2, chip_file); }
    chip_writes++; __real_pcm_write(p, reg, v);
}
static uint8_t sound_read(machine_t *x, int reg) { int64_t t = now(); board_run(machine_now(x) / 2); uint8_t v = board_host_read(reg); sound_ns += now() - t; return v; }
static void sound_write(machine_t *x, int reg, uint8_t v)
{
    int64_t t = now(); board_run(machine_now(x) / 2); if (reg == 8) board_sndres(v >> 7); else board_host_write(reg, v);
    sound_ns += now() - t;
}

static void interpret(ppc_t *s, int32_t k)
{
    static uint32_t last, before; s->budget = k;
    while (s->budget > 0) {
        if (ppc_irq_pending(s)) ppc_take_irq(s);
        if (s->pc == s->idle_pc) s->idle(s);
        uint32_t pc = s->pc, i = ppc_fetch(s, pc); int n = ppc_clocks(i, pc == last + 4 ? before : 0); last = pc; before = i; s->budget -= n; ppc_exec(s, i); if (!n && s->pc == pc) s->budget--;
    }
}

typedef struct { int64_t cpu, link, sound; } cost;
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *what, double *v, int n) { if (!n) return; qsort(v, (size_t)n, sizeof *v, up); printf("%-28s p50 %6.2f  p95 %6.2f  p99 %6.2f  max %6.2f ms\n", what, v[n / 2], v[(int)(n * 0.95)], v[(int)(n * 0.99)], v[n - 1]); }

int main(int c, char **v)
{
    if (c < 5) return 2;
    check = !strcmp(v[1], "check"); if (!check && c < 7) return 2;
    size_t ns; const uint8_t *p = load(v[2], "replay.bin", 0), *smp; const uint32_t *h = (const uint32_t *)(const void *)p; if (h[0] != 0x34475250) return 2;
    nev = h[1]; nframes = h[2]; memcpy(total, h + 4, 28); memcpy(step, h + 11, 28); frames = (const frame_rec *)(const void *)(p + 80); ev = (const event_rec *)(const void *)(frames + nframes);
    const uint64_t *q = (const uint64_t *)(const void *)(ev + nev); for (int k = 0; k < 7; k++) { sums[k] = q; q += total[k] / step[k]; }
    const char *lim = c > (check ? 5 : 7) ? v[check ? 5 : 7] : "0"; int last = atoi(lim); if (!last || last > (int)nframes) last = (int)nframes;

    void (*run)(ppc_t *, int32_t) = interpret; uint8_t *ram;
#ifdef __arm__
    ram = dyn_alloc_ram(); dyn_init(); dyn_clocks = true; if (!getenv("INTERP")) run = dyn_run;
#else
    ram = malloc(PPC_RAM_SIZE);
#endif
    machine_init(&m, ram, load(v[3], "prgrom.bin", 0), load(v[3], "datarom.bin", 0), load(v[2], "m48t58.bin", 0)); machine_set_clock(&m, p + 72);
    m.cg_write = cg; m.cg_comm = cg_poll; m.cg_shared = cg_back; m.sound_write = sound_write; m.sound_read = sound_read; io_write = m.cpu.io_write; m.cpu.io_write = on_write;
    smp = load(v[4], "rfsnd.bin", &ns); if (!board_init(load(v[4], "audiocpu.bin", 0), smp, (uint32_t)ns)) return 3;
    if (getenv("CHIP")) chip_file = fopen(getenv("CHIP"), "wb");
    if (check) { model.comm = at_comm; if (!link_attach(model_open(), 4096, model_step)) return 3; }
    else {
        window = mmap(0, LINK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (window == MAP_FAILED) return 3;
        uint32_t *w = (uint32_t *)(void *)(window + (LINK_CTRL & 0xfffffff)); w[0x10 / 4] = w[0xc4 / 4] = 0x544e4850; w[0x14 / 4] = 1; if (!link_attach(window, 4096, sink)) return 3;
        alarm(180);                                     // a real-time loop would lock the CPU
        cpu_set_t set; CPU_ZERO(&set); CPU_SET(atoi(v[5]), &set); if (sched_setaffinity(0, sizeof set, &set)) perror("affinity");
        struct sched_param sp = { .sched_priority = atoi(v[6]) }; if (sp.sched_priority && sched_setscheduler(0, SCHED_FIFO, &sp)) perror("priority");
    }
    cg_open();
    cost *f = calloc((size_t)last, sizeof *f); int64_t start = now(), t = start;
    for (frame = 0; frame < last && !bad; frame++) {
        machine_run(&m, frames[frame].t, run);
        uint32_t in = frames[frame].in; m.in[0] = (uint8_t)(in >> 24); m.in[1] = (uint8_t)(in >> 16); m.in[2] = (uint8_t)(in >> 8); m.dsw = (uint8_t)in;
        int k; int64_t u = now(); board_run(m.time / 2); board_take(&k, 1); int64_t w = now(); sound_ns += w - u; cg_frame(); u = now(); link_ns += u - w;
        machine_run(&m, frames[frame].t + 14080, run); machine_vblank(&m);          // MAME's vblank, seen from its frame
        u = now(); f[frame] = (cost){ u - t - sound_ns - link_ns, link_ns, sound_ns }; t = u; sound_ns = link_ns = 0;
        if (!check) { usleep(1000); t = now(); }            // as the port does, or Linux takes 50 ms of a real-time thread's second
    }
    double secs = (now() - start) / 1e9; if (chip_file) fclose(chip_file);
    if (check) {
        for (int k = 0; k < 7; k++) printf("%s: %u writes, MAME %u, the same up to %u\n", names[k], count[k], total[k], (count[k] < total[k] ? count[k] : total[k]) / step[k] * step[k]);
        printf("%s: %d frames, %u answers of %u taken; shared RAM at the flips %016llx\n", bad ? "FAIL" : "MATCH", frame, e, nev, (unsigned long long)model_sum);
    }
    printf("%d frames in %.1f s; %llu M clocks, %llu M of them waits passed over; %u copies of %u words, %u single writes, %u waits for a buffer; %llu sound chip writes\n", frame, secs,
           (unsigned long long)m.time / 1000000, (unsigned long long)m.waited / 1000000, cg_stats.copies, cg_stats.words, cg_stats.writes, cg_stats.waits, (unsigned long long)chip_writes);
#ifdef __arm__
    printf("%u blocks of %u instructions, %u KB; %u flushes, %u page faults, %u instructions interpreted\n", dyn_stats.blocks, dyn_stats.insns, dyn_stats.code_bytes / 1024, dyn_stats.flushes, dyn_stats.page_faults, dyn_stats.interpreted);
#endif
    if (check) return bad;
    static const struct { const char *name; int from, to; } part[2] = { { "boot and attract", 0, 1500 }, { "play", 1500, 1 << 30 } };
    double *x = malloc((size_t)last * sizeof *x);
    for (int k = 0; k < 2; k++) {
        int a = part[k].from, b = part[k].to < last ? part[k].to : last; if (a >= b) continue; printf("%s, frames %d to %d\n", part[k].name, a, b);
        #define SHOW(name, value) do { for (int i = a; i < b; i++) x[i - a] = (double)(value) / 1e6; show(name, x, b - a); } while (0)
        SHOW("  PPC", f[i].cpu); SHOW("  sender", f[i].link); SHOW("  PPC and sender", f[i].cpu + f[i].link); SHOW("  sound board", f[i].sound);
    }
    if (c > 8) { FILE *o = fopen(v[8], "w"); if (o) { for (int i = 0; i < last; i++) fprintf(o, "%d %lld %lld %lld\n", i, (long long)f[i].cpu, (long long)f[i].link, (long long)f[i].sound); fclose(o); } }
    return 0;
}
