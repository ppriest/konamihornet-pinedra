// SPDX-License-Identifier: GPL-3.0-or-later
// The dynarec against the interpreter:
//   check_dyn <window> <roms> [chunk]    a replayed window, all registers compared every chunk instructions, RAM at the end
//   check_dyn fuzz <cases> [seed]        blocks of random instructions on random registers
#include "replay.h"
#include "../src/ppc/dynarec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int differ(const ppc_t *a, const ppc_t *b, bool print) {      // a interpreter, b dynarec
    int n = 0;
#define F(name, x, y) if ((x) != (y)) { n++; if (print) fprintf(stderr, "  %-5s interp %08X, dynarec %08X\n", name, (unsigned)(x), (unsigned)(y)); }
    for (int i = 0; i < 32; i++) { char t[8]; snprintf(t, sizeof t, "R%d", i); F(t, a->r[i], b->r[i]); }
    F("PC", a->pc, b->pc) F("LR", a->lr, b->lr) F("CTR", a->ctr, b->ctr) F("CR", ppc_get_cr(a), ppc_get_cr(b))
    F("XER", ppc_get_xer(a), ppc_get_xer(b)) F("MSR", a->msr, b->msr) F("SRR0", a->srr0, b->srr0) F("SRR1", a->srr1, b->srr1)
    F("DAR", a->dar, b->dar) F("ESR", a->esr, b->esr) F("EXISR", a->exisr, b->exisr) F("EXIER", a->exier, b->exier) F("RESV", a->reserve, b->reserve)
    return n;
}

static int window(const char *win, const char *roms, uint32_t chunk) {
    static replay_t a, b; uint32_t total;
    replay_open(&a, win, roms, 0); replay_open(&b, win, roms, dyn_alloc_ram()); dyn_init();
    if (!replay_load_events(&a, win, &total) || !replay_load_events(&b, win, &total)) { fprintf(stderr, "no events.bin: run check_interp first\n"); return 1; }
    for (uint32_t at = 0, k = 0; at < total;) {
        uint32_t stop = k < a.nirq ? a.irq[k].at : total, n = stop - at < chunk ? stop - at : chunk, from = a.cpu.pc;
        for (uint32_t i = 0; i < n; i++) ppc_step(&a.cpu);
        dyn_run(&b.cpu, (int32_t)n); at += n;
        if (differ(&a.cpu, &b.cpu, false) || a.io_at != b.io_at || a.fail || b.fail) {
            fprintf(stderr, "DIVERGENCE in the %u instructions from %08X, up to %u\n", n, from, at);
            differ(&a.cpu, &b.cpu, true); fprintf(stderr, "  device accesses %u, %u\n", a.io_at, b.io_at);
            return 1;
        }
        if (k < a.nirq && at == a.irq[k].at) { uint32_t v = a.irq[k++].vec; if (!replay_raise(&a, v) || !replay_raise(&b, v)) return 1; }
    }
    if (memcmp(a.cpu.ram, b.cpu.ram, PPC_RAM_SIZE)) {
        for (uint32_t i = 0; i < PPC_RAM_SIZE; i++) if (a.cpu.ram[i] != b.cpu.ram[i]) { fprintf(stderr, "RAM differs at %06X\n", i); break; }
        return 1;
    }
    printf("%s: MATCH, %u instructions in chunks of %u, %u device accesses; %u blocks, %u PPC instructions translated to %u bytes, "
           "%.2f%% interpreted, %u page faults\n", win, total, chunk, b.io_at, dyn_stats.blocks, dyn_stats.insns, dyn_stats.code_bytes,
           100.0 * dyn_stats.interpreted / total, dyn_stats.page_faults);
    return 0;
}

// ---------------------------------------------------------------------------------------------------- fuzz
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint32_t fz_read(ppc_t *s, uint32_t a, uint32_t mask) { uint32_t *h = s->host; *h = (*h ^ a ^ mask) * 16777619u; return *h & mask; }
static void fz_write(ppc_t *s, uint32_t a, uint32_t v, uint32_t mask) { uint32_t *h = s->host; *h = (*h ^ a ^ (v & mask) ^ mask << 1) * 16777619u; }
static uint64_t fz_tb(ppc_t *s) { return (uint64_t)*(uint32_t *)s->host * 3; }

static uint32_t value(void) {
    static const uint32_t v[] = { 0, 1, 2, 0x7fffffff, 0x80000000, 0xffffffff, 0x8000, 0xffff8000, 31, 32, 33, 63 };
    uint32_t k = rnd() % 10;
    return k < 3 ? v[rnd() % 12] : k < 8 ? 0x80100000 + (rnd() & 0x7ffc) + (rnd() % 8 ? 0 : rnd() & 3) : k == 8 ? rnd() : 0x7e000000 + (rnd() & 0x1ffffff);
}
static uint32_t insn(int left) {
    static const uint8_t d_ops[] = { 7, 8, 10, 11, 12, 13, 14, 15, 20, 21, 23, 24, 25, 26, 27, 28, 29, 32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 21, 11, 10, 14, 12, 32, 36, 46, 47 };
    static const uint16_t x_ops[] = { 0, 32, 24, 536, 26, 28, 60, 124, 284, 316, 412, 444, 476, 922, 954, 792, 824, 144, 23, 55, 87, 119, 279, 311, 343, 375,
        151, 183, 215, 247, 407, 439, 8, 10, 136, 138, 200, 202, 234, 232, 40, 266, 104, 11, 75, 235, 19, 459, 491, 597, 725, 1014, 534, 662, 790, 918, 20, 150,
        512, 83, 0, 32, 792, 824, 266, 10, 144 };
    static const uint16_t cr_ops[] = { 0, 33, 129, 193, 225, 257, 289, 417, 449 };
    uint32_t k = rnd() % 32, f = rnd() & 0x03ffffff;
    if (k < 14) return (uint32_t)d_ops[rnd() % sizeof d_ops] << 26 | f;
    if (k < 26) { uint32_t xo = x_ops[rnd() % (sizeof x_ops / 2)]; if (rnd() % 24 == 0 && (xo & 0x1f) != 0x17) xo |= 0x200; return 31u << 26 | (f & 0x03fff801) | xo << 1; }
    if (k < 27) return 19u << 26 | (f & 0x03fff800) | (uint32_t)cr_ops[rnd() % 9] << 1;
    if (k < 28) { uint32_t n = rnd() & 1 ? 8 : 9, to = rnd() & 1; return 31u << 26 | (f & 0x03e00000) | n << 16 | (to ? 467u : 339u) << 1; }
    uint32_t skip = 4 * (1 + rnd() % (uint32_t)(left > 6 ? 6 : left < 1 ? 1 : left));       // a forward branch
    static const uint8_t bo[] = { 4, 12, 4, 12, 4, 12, 16, 18, 20, 0, 10 };
    return k == 31 && rnd() % 3 == 0 ? 18u << 26 | skip | (rnd() & 1) : 16u << 26 | (uint32_t)bo[rnd() % 11] << 21 | (f & 0x1f0000) | skip | (rnd() % 8 == 0);
}

static ppc_t a, b, init; static uint8_t rom[0x800000], *ra, *rb; static uint32_t ha, hb;

static bool fails(const uint32_t *code, uint32_t at, uint32_t n, uint32_t h, bool all) {
    for (int i = 0; i < 48; i++) {
        uint32_t be = __builtin_bswap32(code[i]); memcpy(ra + at + 4 * i, &be, 4); memcpy(rb + at + 4 * i, &be, 4);
    }
    a = b = init; a.ram = ra; b.ram = rb; a.host = &ha; b.host = &hb; ha = hb = h;
    for (uint32_t i = 0; i < n; i++) ppc_step(&a);
    dyn_run(&b, (int32_t)n);
    for (int i = 0; i < 48; i++) if (ppc_fetch(&a, 0x80000000 | (at + 4 * (uint32_t)i)) != code[i]) {      // it overwrote itself without isync
        memcpy(rb, ra, PPC_RAM_SIZE); return false;
    }
    return differ(&a, &b, false) || ha != hb || memcmp(ra + 0xf0000, rb + 0xf0000, 0x30000) || (all && memcmp(ra, rb, PPC_RAM_SIZE));
}

static int fuzz(uint32_t cases) {
    ra = calloc(1, PPC_RAM_SIZE); rb = dyn_alloc_ram();
    for (uint32_t i = 0; i < sizeof rom; i++) rom[i] = (uint8_t)(i * 167 >> 3);
    for (uint32_t i = 0xf0000; i < 0x120000; i++) ra[i] = rb[i] = (uint8_t)rnd();
    dyn_init();
    for (uint32_t c = 0; c < cases; c++) {
        uint32_t s0 = seed, at = 0x200000 + (c & 0xff) * 0x1000 + (rnd() & 0xffc), code[48];
        if (!(c & 0xff)) dyn_reset();
        for (int i = 0; i < 48; i++) code[i] = i < 40 ? insn(39 - i) : 0x48000000u | (uint32_t)(-4 * (i - 40) & 0x3fffffc);
        ppc_t *s = &init; memset(s, 0, sizeof *s);
        s->prg = s->data = rom; s->prg_mask = 0x1fffff; s->io_read = fz_read; s->io_write = fz_write; s->timebase = fz_tb;
        for (int i = 0; i < 32; i++) s->r[i] = value();
        s->pc = s->lr = 0x80000000 | at; s->ctr = rnd() % 4; ppc_set_cr(s, rnd()); s->evpr = 0x80300000; s->xer_lo = rnd() % 40; s->ca = rnd() & 1;
        if (rnd() % 16 == 0) s->so = 1;
        uint32_t n = 20 + rnd() % 60, h = rnd();
        if (!fails(code, at, n, h, c % 1000 == 0)) continue;
        for (int i = 0; i < 40; i++) {                  // leave out what the failure does not need
            uint32_t was = code[i]; code[i] = 0x60000000;
            memcpy(rb, ra, PPC_RAM_SIZE); dyn_reset();
            if (!fails(code, at, n, h, true)) code[i] = was;
        }
        memcpy(rb, ra, PPC_RAM_SIZE); dyn_reset(); bool again = fails(code, at, n, h, true);
        fprintf(stderr, "FUZZ case %u, seed %u, %u instructions%s%s\n", c, s0, n, again ? "" : " (not reproduced reduced)", ha != hb ? ", device accesses differ" : "");
        differ(&a, &b, true);
        for (int i = 0; i < 40; i++) if (code[i] != 0x60000000) fprintf(stderr, "  %08X %08X\n", init.pc + 4 * i, code[i]);
        for (int i = 0; i < 32; i++) fprintf(stderr, "%s%08X", i % 8 ? " " : "\n  ", init.r[i]);
        fprintf(stderr, "\n"); return 1;
    }
    printf("fuzz: MATCH, %u cases, %u blocks, %u interpreted, %u page faults\n", cases, dyn_stats.blocks, dyn_stats.interpreted, dyn_stats.page_faults);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    if (!strcmp(argv[1], "fuzz")) { if (argc > 3) seed = (uint32_t)strtoul(argv[3], 0, 0); return fuzz((uint32_t)atoi(argv[2])); }
    return window(argv[1], argv[2], argc > 3 ? (uint32_t)atoi(argv[3]) : 1000);
}
