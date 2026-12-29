// SPDX-License-Identifier: GPL-3.0-or-later
// The machine against a MAME run from power-on (tools/machine_log.py), every device write in order:
//   check_machine <recording folder> <roms> [frames]
// SOUND=1: with the sound board, for tools/chip_compare.py; SOUND=2: and its answers to the PPC, not MAME's.
// LOOSE=1: the order only at each receiver, for a game whose interrupts write between the program's own writes.
// RING=1: the graphics board's writes go through the link into a model of the core, whose RAMs have to be MAME's.
// PLAIN=1: the sound program on Musashi alone. CHIP=file: its writes, as 64-bit cycle and register << 17 | value.
// The CPU runs on MAME's clocks, put right at every write that matches, so that interrupts and the other boards' answers
// come where they came in MAME.
#include "../src/machine/machine.h"
#include "../src/host/cg.h"
#include "../src/host/link.h"
#include "../src/sound/board.h"
#include "../src/sound/pcm.h"
#include "core_model.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct { uint32_t ka, mask, data, srr0; int64_t t; } rec;
enum { W_CG = 1, W_DSP, W_SYS, W_SER, R_CG, R_DSP, R_SYS, R_SER, R_COMM, S_SHARED, S_COMM, S_MAIL, S_CHIP, FRAME };
static const uint32_t TOP[9] = { 0, 0x74000000, 0x78000000, 0x7d000000, 0x40000000, 0x74000000, 0x78000000, 0x7d000000, 0x40000000 };
static const rec *r; static size_t n, wr, ev, rd; static machine_t m; static bool bad;
static bool ring; static uint32_t shared[2][0x4000], comm; static int bank, sharc_bank = 1; static uint8_t mail[2];
static uint64_t writes, late; static int64_t worst; static int frame, last_frame; static int64_t frame_t;
static int joined;                                          // 1: the sound board runs too, 2: and the PPC sees its answers, not MAME's
static uint64_t executed;
static int kind(size_t i) { return r[i].ka & 0xff; }
static uint32_t addr(size_t i) { return r[i].ka >> 8; }

static void *load(const char *dir, const char *name, size_t *len)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); int f = open(p, O_RDONLY); struct stat st;
    if (f < 0 || fstat(f, &st)) { perror(p); exit(2); }
    void *b = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, f, 0); close(f); if (len) *len = (size_t)st.st_size;
    return b;
}

// ---- the other boards, from the recording ----
// MAME runs the CPUs in turns, so what the PPC sees goes by the order in the file, not by the other CPU's time. Its own
// accesses are the clock: everything before the first one still to come has happened. Polls of the status are recorded
// only when they see something new.
enum { NEAR = 8 }; static size_t upto, this_write;                      // or the access itself, where it is known
static void others(void)
{
    int64_t t = machine_now(&m) + NEAR;
    for (; ev < n; ev++) {
        int k = kind(ev); uint32_t a = addr(ev), v = r[ev].data;
        if (upto ? ev >= upto : k <= R_COMM && r[ev].t > t) break;
        if (k == R_COMM) comm = v;
        else if (k == W_DSP) { if (a == 0x0c0000 && (r[ev].mask >> 24)) sharc_bank = ~v >> 24 & 1; }
        else if (k == S_SHARED) { uint32_t *w = &shared[sharc_bank][(a & 0x7fff) >> 1]; *w = a & 1 ? (*w & 0xffff0000) | (v & 0xffff) : (*w & 0xffff) | v << 16; if (ring) model.shared[sharc_bank][(a & 0x7fff) >> 1] = *w; }
        else if (k == S_MAIL && (a >> 1 & 7) < 2 && (r[ev].mask & 0xff)) mail[a >> 1 & 7] = (uint8_t)v;
    }
}
// ---- through the ring, into the model of the core, and straight into the RAMs here: both have to be the same ----
static uint32_t tile[0x8000], chars[0x80000], ring_comms[64]; static uint64_t comm_in, comm_out, compared;
static void ring_comm(unsigned e, uint32_t v) { if (ring_comms[comm_out++ & 63] != (v ^ e << 28)) { printf("the ring's COMM write %llu is %08X/%X\n", (unsigned long long)comm_out, v, e); bad = true; } }
static void same(const char *what, const void *a, const void *b, size_t bytes)
{
    compared += bytes / 4; if (bad || !memcmp(a, b, bytes)) return;
    const uint32_t *x = a, *y = b; size_t i = 0; while (x[i] == y[i]) i++;
    printf("the ring's %s differs in frame %d: word %zX is %08X, not %08X\n", what, frame, i, y[i], x[i]); bad = true;
}
static void compare(bool whole)
{
    int64_t t = 0; uint32_t f = link_fence(); link_send(); while (!link_done(f)) link_waiting(&t, 1000);
    same("shared RAM", shared, model.shared, sizeof shared); if (!whole) return;
    same("tilemap RAM", tile, model.tile, sizeof tile); same("registers", m.cg_reg, model.reg, sizeof m.cg_reg); if (!(frame % 100)) same("character RAM", chars, model.chars, sizeof chars);
}

static uint32_t on_comm(machine_t *x)
{
    (void)x; others(); if (!ring) return comm;
    model.status = comm; model_step(); uint32_t v = cg_comm(); if (v != comm) { printf("status through the link %08X, not %08X\n", v, comm); bad = true; }
    return v;
}
static uint32_t on_shared(machine_t *x, uint32_t a) { (void)x; others(); return ring ? cg_shared(a) : shared[bank][a >> 2]; }
static uint8_t sound_read(machine_t *x, int reg)
{
    (void)x; others(); if (joined < 2) return reg < 2 ? mail[reg] : 0;
    board_run(machine_now(&m) / 2); return board_host_read(reg);
}
static void sound_write(machine_t *x, int reg, uint8_t v)
{
    (void)x; if (!joined) return;
    board_run(machine_now(&m) / 2); if (reg == 8) board_sndres(v >> 7); else board_host_write(reg, v);
}
static uint32_t bits(unsigned e) { return (e & 8 ? 0xff000000 : 0) | (e & 4 ? 0xff0000 : 0) | (e & 2 ? 0xff00 : 0) | (e & 1 ? 0xff : 0); }
static void on_write(machine_t *x, int target, unsigned e, uint32_t a, uint32_t v)
{
    (void)x; uint32_t k = bits(e);
    if (target == CG_COMM) { upto = this_write; others(); upto = 0; }     // what the SHARC does after it comes after it
    if (ring) {
        if (target == CG_COMM) { ring_comms[comm_in++ & 63] = v ^ e << 28; }
        cg_write(target, e, a, v);
        if (target == CG_TILE || target == CG_CHAR) { uint32_t *w = target == CG_TILE ? &tile[a >> 2] : &chars[(m.cg_reg[0x30 / 4] & 7) * 0x10000 + (a >> 2)]; *w = (*w & ~k) | (v & k); }
    }
    if (target == CG_SHRAM) shared[bank][a >> 2] = (shared[bank][a >> 2] & ~k) | (v & k);
    else if (target == CG_COMM && (e & 8)) { bank = v >> 24 & 1; }
    if (ring && target == CG_COMM) compare(false);
}

// ---- the PPC's accesses ----
static size_t rs; static uint64_t reads, unmatched; static int64_t entered;
static uint32_t (*io_read)(ppc_t *, uint32_t, uint32_t); static void (*io_write)(ppc_t *, uint32_t, uint32_t, uint32_t);
static void next(size_t *i, int a, int b) { while (*i < n && (kind(*i) < a || kind(*i) > b)) ++*i; }
static void at(int64_t t) { if (m.time + m.slice - t < 1 << 30) m.cpu.budget = (int32_t)(m.time + m.slice - t); }
// With its own sound board the PPC waits for other times, so an interrupt's writes come between others of the program's.
// What has to stay is the order at each receiver: the graphics board (the tilemap's scroll apart, which
// the interrupt writes), the sound board, the rest.
static bool loose; static uint64_t streams[7]; static size_t at_stream[7];
static int stream_of(int k, uint32_t a, uint32_t mask)
{
    if (k <= W_DSP) return k == W_CG && a == 0x10 ? 3 : k == W_CG && a >= 0x80000 ? 2 : 0;
    if (k == W_SYS && (a >> 16 == 3 || (a == 0x010004 && mask >> 24))) return 1;
    return k == W_SYS && a == 0x010004 && mask == 0xff00 ? 4 : k == W_SYS && a == 0x010004 && mask == 0xff ? 5 : k == W_SYS && a == 0x010000 ? 6 : 2;
}
static void check_stream(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    static const char *const names[7] = { "graphics", "sound", "other", "scroll", "watchdog", "interrupt", "LED" };
    int k = 1; while (k < W_SER && a >> 24 != TOP[k] >> 24) k++;
    int q = stream_of(k, a & 0xffffff, mask); size_t *i = &at_stream[q];
    while (*i < n && (kind(*i) > W_SER || stream_of(kind(*i), addr(*i), r[*i].mask) != q)) ++*i;
    if (*i == n) return;
    const rec *w = &r[*i]; int64_t d = machine_now(&m) - w->t;
    if ((TOP[kind(*i)] | addr(*i)) != a || w->mask != mask || ((w->data ^ v) & mask)) {
        printf("DIFFERENT %s write %llu, frame %d + %lld: %08X/%08X = %08X at pc %08X, MAME %08X/%08X = %08X, time off by %lld\n", names[q], (unsigned long long)streams[q], frame,
               (long long)(machine_now(&m) - frame_t), a, mask, v & mask, s->pc, TOP[kind(*i)] | addr(*i), w->mask, w->data & w->mask, (long long)d);
        bad = true; s->budget = 0; return;
    }
    if (llabs(d) > 200) late++;
    if (llabs(d) > llabs(worst)) worst = d;
    if (llabs(d) < 20000) at(w->t);
    streams[q]++; writes++; this_write = *i; wr = ++*i;
}
static void check_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask)
{
    if (loose && !bad) { check_stream(s, a, v, mask); io_write(s, a, v, mask); return; }
    if (!bad) {
        next(&wr, W_CG, W_SER);
        if (wr == n) { s->budget = 0; return; }
        const rec *w = &r[wr]; uint32_t want = TOP[kind(wr)] | addr(wr);
        if (want != a || w->mask != mask || ((w->data ^ v) & mask)) {
            printf("DIFFERENT write %llu, frame %d + %lld: %08X/%08X = %08X at pc %08X, MAME %08X/%08X = %08X, frame time off by %lld\n", (unsigned long long)writes, frame,
                   (long long)(machine_now(&m) - frame_t), a, mask, v & mask, s->pc, want, w->mask, w->data & w->mask, (long long)(machine_now(&m) - w->t));
            bad = true; s->budget = 0;
        } else {
            int64_t d = machine_now(&m) - w->t; if (llabs(d) > 200) late++;
            if (getenv("ACK") && a == 0x7d010004 && mask == 0xff && frame % 50 == 0) printf("frame %d ack off by %lld\n", frame, (long long)d);
            if (llabs(d) > llabs(worst)) { worst = d; if (getenv("LATE")) printf("write %llu frame %d off by %lld at pc %08X\n", (unsigned long long)writes, frame, (long long)d, s->pc); }
            at(w->t); writes++; this_write = wr++;
        }
    }
    io_write(s, a, v, mask);
}
static uint32_t check_read(ppc_t *s, uint32_t a, uint32_t mask)
{
    if (a >> 24 == 0x7d && !bad) {                          // every one of these is in the recording, but a poll may come once more or less
        int64_t now = machine_now(&m); next(&rs, R_SYS, R_SYS);
        while (rs < n && r[rs].t < now - 300) { rs++; unmatched++; next(&rs, R_SYS, R_SYS); }
        if (rs < n && r[rs].t < now + 300 && addr(rs) == (a & 0xffffff) && r[rs].mask == mask) {
            if (getenv("ENTRY") && a == 0x7d000000 && frame % 100 == 0) printf("entry %lld\n", (long long)(now - entered));
            at(r[rs].t); reads++;
            upto = rs; uint32_t v = io_read(s, a, mask); upto = 0;
            if (((v ^ r[rs].data) & mask) && !(joined == 2 && a == 0x7d030000)) { printf("DIFFERENT read, frame %d: %08X/%08X = %08X at pc %08X, MAME %08X\n", frame, a, mask, v, s->pc, r[rs].data); bad = true; s->budget = 0; }
            rs++; return v;
        }
        unmatched++;
    }
    uint32_t v = io_read(s, a, mask);
    if (a >> 16 == 0x7408 && !bad) {                        // the gun board's answers
        static size_t g; do next(&g, R_CG, R_CG); while (g < n && addr(g) < 0x80000 && ++g);
        if (g < n && (addr(g) != (a & 0xffffff) || r[g].mask != mask || ((r[g].data ^ v) & mask))) { printf("DIFFERENT gun answer, frame %d: %08X/%08X = %08X at pc %08X, MAME %08X/%08X = %08X\n", frame, a, mask, v, s->pc, 0x74000000 | addr(g), r[g].mask, r[g].data); bad = true; s->budget = 0; }
        g++;
    }
    if (a >> 16 == 0x7800 && !bad) {                        // what the PPC reads back
        next(&rd, R_DSP, R_DSP);
        if (rd < n && (addr(rd) != (a & 0xffffff) || ((r[rd].data ^ v) & mask))) {
            printf("DIFFERENT read back, frame %d: %08X = %08X at pc %08X, MAME %08X = %08X\n", frame, a, v, s->pc, 0x78000000 | addr(rd), r[rd].data); bad = true; s->budget = 0;
        }
        rd++;
    }
    return v;
}

// ---- the sound chip ----
static uint64_t chip_writes, chip_hash;
void __real_fast_place(uint16_t *, int);
void __wrap_fast_place(uint16_t *rom, int on) { if (!getenv("PLAIN")) __real_fast_place(rom, on); }
void __real_pcm_write(pcm *, unsigned, uint16_t);
void __wrap_pcm_write(pcm *p, unsigned reg, uint16_t v)
{
    static FILE *out; if (!out && getenv("CHIP")) out = fopen(getenv("CHIP"), "wb");
    int64_t w[2] = { board_time(), (int64_t)reg << 17 | v }; if (out) fwrite(w, 8, 2, out);
    chip_hash = (chip_hash ^ (uint64_t)(w[0] << 27 ^ w[1])) * 0x9E3779B97F4A7C15ull; chip_hash ^= chip_hash >> 31;
    chip_writes++;
    __real_pcm_write(p, reg, v);
}

// ---- MAME's clocks, and where its recompiler looks at them ----
static bool memory(uint32_t i)
{
    int op = (int)(i >> 26), x = i >> 1 & 0x1f; return (op >= 32 && op < 48) || (op == 31 && (x == 23 || x == 21 || x == 22 || x == 20));
}
static uint32_t trail[1 << 16];
static bool step(ppc_t *s)                                 // true: MAME would look at the time now
{
    static uint32_t before, enabled; static int64_t hold;
    if (s->exier != enabled) { enabled = s->exier; hold = machine_now(&m) + 200; }          // MAME does not look at once when the program lets a waiting interrupt in
    if (ppc_irq_pending(s) && machine_now(&m) >= hold) { ppc_take_irq(s); before = 0; }
    uint32_t pc = s->pc, i = ppc_fetch(s, pc);
    s->budget -= ppc_clocks(i, before); if (!bad) trail[executed++ & 0xffff] = pc;
    ppc_exec(s, i);
    bool jump = s->pc != pc + 4; before = jump ? 0 : i;
    return jump || memory(i);
}
static void run(ppc_t *s, int32_t k) { (void)k; while (!step(s) || s->budget > 0); }

// Interrupts have to come before the same instruction as in MAME, or the program leaves its wait loop at another place. The
// recording says which one with an interrupt routine's first access, i. Runs up to there, or to t if that is not found.
static unsigned elsewhere;
static void up_to(size_t i, int64_t t)
{
    machine_run(&m, t - 6, run);
    for (next(&wr, W_CG, W_SER); !bad && (m.cpu.pc != r[i].srr0 || (wr < i && !loose)) && m.time < t + 200; next(&wr, W_CG, W_SER)) {
        m.slice = m.cpu.budget = 64; step(&m.cpu); m.time = machine_now(&m); m.slice = m.cpu.budget = 0;
        machine_events(&m);
    }
    if (getenv("SHOW") && atoi(getenv("SHOW")) == frame) printf("kind %d due %lld, at %08X %lld\n", kind(i), (long long)(t - frame_t), m.cpu.pc, (long long)(m.time - frame_t));
    if (m.cpu.pc != r[i].srr0 || (wr < i && !loose)) { elsewhere++; if (getenv("LATE")) printf("frame %d + %lld: no interrupt before %08X\n", frame, (long long)(t - frame_t), r[i].srr0); }
}
// The vblank comes 14,080 clocks after MAME's frame, which is where the inputs change. ENTRY: from the interrupt to IN2, or to
// the write that takes the interrupt back, whichever the game does first.
enum { VBLANK = 14080, ENTRY = 113, ENTRY_ACK = 62 };
static bool timed;                                          // the Voodoo has its video timing, which changes the length of MAME's frame
static void vblank(size_t f)
{
    static int64_t before, length; if (before && !timed) { int64_t l = r[f].t - before; if (!length) length = l; timed = l != length; }
    before = r[f].t;
    int64_t t = r[f].t + VBLANK; size_t i = f + 1;
    machine_run(&m, t - 400, run);
    while (i < n && r[i].t < t + 400 && !(r[i].t >= t && ((kind(i) == R_SYS && addr(i) == 0 && r[i].mask == 0xff00) || (kind(i) == W_SYS && addr(i) == 0x10004 && r[i].mask == 0xff)))) i++;
    if (i < n && r[i].t < t + 400 && r[i].srr0) up_to(i, r[i].t - (kind(i) == R_SYS ? ENTRY : ENTRY_ACK)); else machine_run(&m, t, run);
    entered = m.time; if (timed) machine_vblank(&m);
}

int main(int c, char **v)
{
    if (c < 3) return 2;
    size_t len; r = load(v[1], "machine.bin", &len); n = len / sizeof *r;
    last_frame = c > 3 ? atoi(v[3]) : 1 << 30;
    machine_init(&m, malloc(PPC_RAM_SIZE), load(v[2], "prgrom.bin", 0), load(v[2], "datarom.bin", 0), load(v[1], "m48t58.bin", 0));
    char chip[512]; snprintf(chip, sizeof chip, "%s/security.bin", v[2]); if (!access(chip, F_OK)) machine_security(&m, load(v[2], "security.bin", 0));
    m.cg_write = on_write; m.cg_comm = on_comm; m.cg_shared = on_shared; m.sound_write = sound_write; m.sound_read = sound_read;
    io_read = m.cpu.io_read; io_write = m.cpu.io_write; m.cpu.io_read = check_read; m.cpu.io_write = check_write;
    if (getenv("SOUND")) {
        joined = atoi(getenv("SOUND")); size_t ns; const uint8_t *smp = load(v[2], "rfsnd.bin", &ns);
        if (!board_init(load(v[2], "audiocpu.bin", 0), smp, (uint32_t)ns)) return 3;
    }
    loose = joined == 2 || getenv("LOOSE");
    if (getenv("RING")) { ring = true; model.comm = ring_comm; if (!link_attach(model_open(), 4096, model_step)) return 3; cg_open(); }
    // the clock MAME started with, from the first time the game looks
    uint8_t now[7] = { 0 }; int64_t ticks = 0; unsigned have = 0;
    for (size_t i = 0; i < n && have != 0x7f; i++) if (kind(i) == R_SYS && addr(i) >= 0x21ff8 && addr(i) < 0x22000)
        for (unsigned k = 0; k < 4; k++) { int q = (int)(addr(i) - 0x21ff9 + k); if (q >= 0 && r[i].mask << 8 * k >> 24 && !(have >> q & 1)) { now[q] = (uint8_t)(r[i].data >> (24 - 8 * k)); have |= 1u << q; if (!q) ticks = r[i].t / MACHINE_HZ; } }
#define BIN(x) ((x >> 4) * 10 + (x & 15))
#define BCD(x) (uint8_t)((x) / 10 << 4 | (x) % 10)
    int64_t sec = BIN(now[2]) * 3600 + BIN(now[1]) * 60 + BIN(now[0]) - ticks; sec = (sec + 86400) % 86400;
    now[0] = BCD(sec % 60); now[1] = BCD(sec / 60 % 60); now[2] = BCD(sec / 3600); machine_set_clock(&m, now);
    for (size_t f = 0; f < n && !bad && frame < last_frame; f++) {
        if (kind(f) != FRAME) continue;
        machine_run(&m, r[f].t, run); frame_t = r[f].t; frame++;
        m.in[0] = (uint8_t)(r[f].data >> 24); m.in[1] = (uint8_t)(r[f].data >> 16); m.in[2] = (uint8_t)(r[f].data >> 8); m.dsw = (uint8_t)r[f].data;
        for (int k = 0; k < 4; k++) m.analog[k] = (uint16_t)((k < 2 ? r[f].mask : r[f].srr0) >> 16 * (k & 1));
        if (joined) { int k; board_run(frame_t / 2); board_take(&k, 1); }
        if (ring) { cg_frame(); compare(true); }
        if (bad) break;
        vblank(f);
    }
    printf("%s: %d frames, %llu writes and %llu reads the same, %llu reads without a partner, %llu M instructions; time off by at most %lld clocks, %llu writes by over 200; %u interrupts elsewhere\n", bad ? "FAIL" : "MATCH", frame,
           (unsigned long long)writes, (unsigned long long)reads, (unsigned long long)unmatched, (unsigned long long)executed / 1000000, (long long)worst, (unsigned long long)late, elsewhere);
    if (ring) printf("%s: %llu COMM writes through the ring, %llu M words of the boards' RAM compared; %u copies of %u words, %u single writes, %u reads, %u waits for a buffer\n", bad || comm_in != comm_out ? "FAIL" : "MATCH", (unsigned long long)comm_out, (unsigned long long)compared / 1000000,
        cg_stats.copies, cg_stats.words, cg_stats.writes, cg_stats.reads, cg_stats.waits);
    if (joined) printf("sound chip: %llu writes, with their cycles %016llx\n", (unsigned long long)chip_writes, (unsigned long long)chip_hash);
    if (bad) { for (int k = 0xc0; k <= 0xe0; k++) if (m.cpu.dcr[k]) printf("DCR %02X=%08X ", k, m.cpu.dcr[k]); printf("EXIER %08X EXISR %08X TCR %08X PIT %08X serial", m.cpu.exier, m.cpu.exisr, m.cpu.tcr, m.cpu.pit); for (int k = 0; k < 9; k++) printf(" %02X", m.serial[k]); puts(""); }
    if (bad && getenv("TRAIL")) for (uint64_t k = executed - (uint64_t)atoi(getenv("TRAIL")); k < executed; k++) printf("%08X %08X\n", trail[k & 0xffff], ppc_fetch(&m.cpu, trail[k & 0xffff]));
    if (getenv("RAM")) { FILE *o = fopen(getenv("RAM"), "wb"); if (o) { fwrite(m.cpu.ram, 1, PPC_RAM_SIZE, o); fclose(o); } }
    return bad;
}
