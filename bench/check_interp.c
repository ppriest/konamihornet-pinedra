// SPDX-License-Identifier: GPL-3.0-or-later
// The interpreter against MAME's trace, every register before every instruction:
//   check_interp <window> <roms> [instructions]
// Writes <window>/events.bin, which replays the window without the trace.
//
// MAME's recompiler does not store a CR or XER result that is overwritten before it is read, so a difference in those
// two alone counts only if it lasts 64 instructions.
#include "replay.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { NREG = 37, FLAG_WINDOW = 64 };
static const char *name(int i) {
    static char b[8]; static const char *n[] = { "CR", "LR", "CTR", "XER", "MSR" };
    if (i < 32) { snprintf(b, sizeof b, "R%d", i); return b; } return n[i - 32];
}
typedef struct { uint32_t v[NREG], pc; char text[48]; } line_t;

static uint32_t hex(const char *p) { uint32_t v = 0; for (int i = 0; i < 8; i++) { int c = p[i]; v = v << 4 | (uint32_t)(c <= '9' ? c - '0' : (c & 15) + 9); } return v; }
static bool next_line(FILE *f, line_t *l) {
    char b[1024];
    while (fgets(b, sizeof b, f)) {
        if (strlen(b) < 9 * NREG + 10 || b[9 * NREG + 8] != ':') continue;
        for (int i = 0; i < NREG; i++) l->v[i] = hex(b + 9 * i);
        l->pc = hex(b + 9 * NREG);
        snprintf(l->text, sizeof l->text, "%.40s", b + 9 * NREG + 10); l->text[strcspn(l->text, "\r\n")] = 0;
        return true;
    }
    return false;
}

int main(int argc, char **argv) {
    if (argc < 3) return 2;
    static replay_t r; replay_open(&r, argv[1], argv[2], 0);
    uint32_t limit = argc > 3 ? (uint32_t)atoi(argv[3]) : ~0u, n = 0, open = 0, transient = 0;
    char p[512]; snprintf(p, sizeof p, "%s/trace.tr", argv[1]);
    FILE *f = fopen(p, "rb"); if (!f) { perror(p); return 1; }
    setvbuf(f, 0, _IOFBF, 1 << 20);
    ppc_t *s = &r.cpu;
    uint32_t capi = 1024, capt = 1024; r.irq = malloc(capi * sizeof *r.irq); r.tb = malloc(capt * 4);
    bool flags_open = false, tb_pending = false; int tb_reg = 0, bad = 0;
    line_t l, prev = { 0 };
    while (n < limit && next_line(f, &l)) {
        if (tb_pending) {
            if (r.ntb == capt) r.tb = realloc(r.tb, (capt *= 2) * 4);
            r.tb[r.ntb++] = s->r[tb_reg] = l.v[tb_reg]; tb_pending = false;
        }
        uint32_t vec = l.pc - (s->evpr & 0xffff0000);
        if (s->pc != l.pc && (vec == 0x500 || vec == 0x1000)) {
            if (!replay_raise(&r, vec)) { fprintf(stderr, "interrupt %X at %u is not enabled\n", vec, n); bad = 1; break; }
            if (r.nirq == capi) r.irq = realloc(r.irq, (capi *= 2) * sizeof *r.irq);
            r.irq[r.nirq++] = (irq_t){ n, vec };
        }
        uint32_t v[NREG]; memcpy(v, s->r, 128);
        v[32] = ppc_get_cr(s); v[33] = s->lr; v[34] = s->ctr; v[35] = ppc_get_xer(s); v[36] = s->msr;
        bool hard = s->pc != l.pc || memcmp(v, l.v, 128) || v[33] != l.v[33] || v[34] != l.v[34] || v[36] != l.v[36];
        bool soft = v[32] != l.v[32] || v[35] != l.v[35];
        if (soft && !flags_open) { flags_open = true; open = n; }
        if (!soft && flags_open) { flags_open = false; transient++; }
        if (hard || r.fail || (flags_open && n - open >= FLAG_WINDOW)) {
            fprintf(stderr, "DIVERGENCE before instruction %u%s\n  after %08X %s\n  PC MAME %08X %s, here %08X\n", n,
                    hard || r.fail ? "" : " (CR/XER, open for 64)", prev.pc, prev.text, l.pc, l.text, s->pc);
            for (int i = 0; i < NREG; i++) if (v[i] != l.v[i]) fprintf(stderr, "  %-3s MAME %08X, here %08X\n", name(i), l.v[i], v[i]);
            bad = 1; break;
        }
        uint32_t insn = ppc_fetch(s, s->pc);
        if (is_tb_read(insn)) { tb_pending = true; tb_reg = insn >> 21 & 31; }
        ppc_exec(s, insn);
        if (r.ended) break;                     // this instruction needs an access the log does not have
        prev = l; n++;
    }
    s->budget = (int32_t)n;
    if (!bad) replay_save_events(&r, argv[1]);
    printf("%s: %s, %u instructions, %u of %u device accesses, %u interrupts, %u timebase reads, %u transient CR/XER differences%s\n",
           argv[1], bad ? "FAIL" : "MATCH", n, r.io_at, r.nio, r.nirq, r.ntb, transient,
           r.ended ? ", stopped at the end of the device log" : "");
    return bad;
}
