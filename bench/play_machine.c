// SPDX-License-Identifier: GPL-3.0-or-later
// The whole PPC side with the sound board and the sender, the SHARC's answers and the inputs replayed (tools/machine_replay.py):
//   play_machine check <recording folder> <roms> <sound roms> [frames]          the writes against MAME's; the ring runs into a model of the core
//   play_machine time <recording folder> <roms> <sound roms> <cpu> <priority> [frames] [file]      what each frame takes, a line each in the file
// Nothing is put right on the way, as in the port. On the ARM the recompiler runs it,
// elsewhere, or with INTERP=1, the interpreter. CHIP=file: the sound program's writes, for tools/chip_compare.py.
// POKES=frame:address:value,...: work RAM bytes set in every frame from that one on, hex but for the frame (the recording's CORE_POKES).
// EARLY=1: vblanks from power-on, as the core gives them, not from when the Voodoo has its timing.
// WRITES=file: the graphics board's, four words each: address, mask, data, time in 16 clocks.
#define _GNU_SOURCE
#include "../src/host/cg.h"
#include "../src/host/link.h"
#include "../src/machine/machine.h"
#include "../src/sound/board.h"
#include "../src/sound/pcm.h"
#include "core_model.h"
#include "recorded.h"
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

static machine_t m; static bool check, early; static uint32_t shared[2][0x4000], bank, comm;
static int64_t sound_ns, link_ns;
static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void on_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    static FILE *log; if (check && !log && getenv("WRITES")) log = fopen(getenv("WRITES"), "wb");
    if (log && rec_stream(a, mask) == 0) { uint32_t w[4] = { a, mask, v & mask, (uint32_t)(machine_now(&m) >> 4) }; fwrite(w, 4, 4, log); }
    rec_write(a, v, mask, check); rec_io_write(s, a, v, mask);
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
    for (; rec_event < rec_nevents && rec_events[rec_event].key <= rec_count[0] && (int64_t)rec_events[rec_event].t16 * 16 <= machine_now(&m); rec_event++) {
        uint32_t a = rec_events[rec_event].word, v = rec_events[rec_event].data;
        if (a >> 31) { if (!poll) return; comm = v; rec_event++; return; }
        uint32_t *w = &shared[a >> 16 & 1][(a & 0x7fff) >> 1]; *w = a & 1 ? (*w & 0xffff0000) | (v & 0xffff) : (*w & 0xffff) | v << 16;
    }
}
// Polls close together with no other device access between them: the program waits, for an answer or for its next interrupt
static uint32_t cg_poll(machine_t *x)
{
    static int64_t last; static uint32_t accesses, seen; static int same; uint32_t was = comm; answers(true);
    int64_t t = machine_now(x); same = comm == was && x->accesses == accesses + 1 && t - last < 400 && seen == comm ? same + 1 : 0; accesses = x->accesses; seen = comm;
    if (same >= 3) { int64_t to = rec_event < rec_nevents && rec_events[rec_event].key <= rec_count[0] && (int64_t)rec_events[rec_event].t16 * 16 > t ? (int64_t)rec_events[rec_event].t16 * 16 : INT64_MAX; machine_skip(x, to); }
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

static void pokes(void)
{
    static struct { int from; uint32_t at, v; } p[4]; static int n = -1; const char *e = getenv("POKES");
    if (n < 0) for (n = 0; e && n < 4 && sscanf(e, "%d:%x:%x", &p[n].from, &p[n].at, &p[n].v) == 3; n++) if ((e = strchr(e, ','))) e++;
    for (int i = 0; i < n; i++) { uint8_t *b = &m.cpu.ram[p[i].at % PPC_RAM_SIZE]; if (rec_frame + 1 >= p[i].from && *b != (uint8_t)p[i].v) *b = (uint8_t)p[i].v; }
}

typedef struct { int64_t cpu, link, sound; } cost;
static int up(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static void show(const char *what, double *v, int n) { if (!n) return; qsort(v, (size_t)n, sizeof *v, up); printf("%-28s p50 %6.2f  p95 %6.2f  p99 %6.2f  max %6.2f ms\n", what, v[n / 2], v[(int)(n * 0.95)], v[(int)(n * 0.99)], v[n - 1]); }

int main(int c, char **v)
{
    if (c < 5) return 2;
    early = rec_early = getenv("EARLY");
    check = !strcmp(v[1], "check"); if (!check && c < 7) return 2;
    size_t ns; const uint8_t *smp; if (!rec_open(v[2])) return 2;
    const char *lim = c > (check ? 5 : 7) ? v[check ? 5 : 7] : "0"; int last = atoi(lim); if (!last || last > (int)rec_nframes) last = (int)rec_nframes;

    void (*run)(ppc_t *, int32_t) = interpret; uint8_t *ram;
#ifdef __arm__
    ram = dyn_alloc_ram(); dyn_init(); dyn_clocks = true; if (!getenv("INTERP")) run = dyn_run;
#else
    ram = malloc(PPC_RAM_SIZE);
#endif
    machine_init(&m, ram, rec_load(v[3], "prgrom.bin", 0), rec_load(v[3], "datarom.bin", 0), rec_load(v[2], "m48t58.bin", 0)); machine_set_clock(&m, rec_clock);
    if (rec_security(v[3])) machine_security(&m, rec_security(v[3]));
    m.cg_write = cg; m.cg_comm = cg_poll; m.cg_shared = cg_back; m.sound_write = sound_write; m.sound_read = sound_read; rec_io_write = m.cpu.io_write; m.cpu.io_write = on_write;
    smp = rec_load(v[4], "rfsnd.bin", &ns); if (!board_init(rec_load(v[4], "audiocpu.bin", 0), smp, (uint32_t)ns)) return 3;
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
    for (rec_frame = 0; rec_frame < last && !rec_bad; rec_frame++) {
        machine_run(&m, rec_frames[rec_frame].t, run);
        rec_inputs(m.in, &m.dsw, m.analog, rec_frame); pokes();
        int k; int64_t u = now(); board_run(m.time / 2); board_take(&k, 1); int64_t w = now(); sound_ns += w - u; cg_frame(); u = now(); link_ns += u - w;
        machine_run(&m, rec_frames[rec_frame].t + 14080, run); if (rec_frames[rec_frame].vblank || early) machine_vblank(&m);          // MAME's vblank, seen from its frame
        u = now(); f[rec_frame] = (cost){ u - t - sound_ns - link_ns, link_ns, sound_ns }; t = u; sound_ns = link_ns = 0;
        if (!check) { usleep(1000); t = now(); }            // as the port does, or Linux takes 50 ms of a real-time thread's second
    }
    double secs = (now() - start) / 1e9; if (chip_file) fclose(chip_file);
    if (check) {
        if (getenv("RAM")) { FILE *o = fopen(getenv("RAM"), "wb"); if (o) { fwrite(m.cpu.ram, 1, PPC_RAM_SIZE, o); fclose(o); } }
        if (getenv("REGS")) { printf("pc %08X lr %08X msr %08X exier %08X exisr %08X srr0 %08X comm %08X bank %u\n", m.cpu.pc, m.cpu.lr, m.cpu.msr, m.cpu.exier, m.cpu.exisr, m.cpu.srr0, comm, bank); for (int i = 0; i < 32; i++) printf("r%d %08X%s", i, m.cpu.r[i], i % 8 == 7 ? "\n" : "  ");
            for (uint32_t i = rec_event; i < rec_event + 3 && i < rec_nevents; i++) printf("event %u: after %u writes, %.3f M clocks, %08X = %08X\n", i, rec_events[i].key, rec_events[i].t16 / 65536e0 * 1.048576, rec_events[i].word, rec_events[i].data); }
        rec_report();
        printf("%s%s: %d frames, %u answers of %u taken; shared RAM at the flips %016llx\n", rec_bad ? "FAIL" : "MATCH", !rec_bad && rec_event < rec_nevents && last == (int)rec_nframes ? ", BUT NOT TO THE END" : "", rec_frame, rec_event, rec_nevents, (unsigned long long)model_sum);
    }
    printf("%d frames in %.1f s; %llu M clocks, %llu M of them waits passed over; %u copies of %u words, %u single writes, %u waits for a buffer; %llu sound chip writes\n", rec_frame, secs,
           (unsigned long long)m.time / 1000000, (unsigned long long)m.waited / 1000000, cg_stats.copies, cg_stats.words, cg_stats.writes, cg_stats.waits, (unsigned long long)chip_writes);
#ifdef __arm__
    printf("%u blocks of %u instructions, %u KB; %u flushes, %u page faults, %u instructions interpreted\n", dyn_stats.blocks, dyn_stats.insns, dyn_stats.code_bytes / 1024, dyn_stats.flushes, dyn_stats.page_faults, dyn_stats.interpreted);
#endif
    if (check) return rec_bad;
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
