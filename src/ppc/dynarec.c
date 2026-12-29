// SPDX-License-Identifier: GPL-3.0-or-later
// A block runs from its entry to an instruction that must leave it; conditional branches leave through stubs, so a
// block has one entry and several exits. A block that overwrites itself is followed only after an isync. PPC registers are cached in r1-r8 inside a block. Compares are kept as
// (register, operand) and emitted at the branch that uses them, or written to the CR where the block is left.
//
//   r0 r12 lr  scratch      r9  budget left            r10  RAM      r11  ppc_t
//
// Loads and stores test for aligned RAM. ROM and devices are reached through the shared `load` and `store` routines with
// the cached registers left in place: a device sees the budget but not the registers or the pc. Misaligned accesses and
// every instruction not translated here go through ppc_exec(), one instruction at a time.
#define _GNU_SOURCE
#include "dynarec.h"
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

enum { CODE_SIZE = 30 << 20, MAX_LEN = 64, MAX_BLOCKS = 32768, FAST = 4096, HASH = 16384 };        // a branch reaches 32 MB
enum { R12 = 12, LR = 14, PC = 15, BUD = 9, RAM = 10, ST = 11 };
enum { AND, EOR, SUB, RSB, ADD, ADC, SBC, RSC, TST, TEQ, CMP, CMN, ORR, MOV, BIC, MVN };
enum { LSL, LSR, ASR, ROR };
enum { C_EQ, C_NE, C_CS, C_CC, C_HI = 8, C_LS, C_GE, C_LT, C_GT, C_LE, C_AL };
#define OFF(f) ((int)offsetof(ppc_t, f) + 0 * (int)sizeof(char[offsetof(ppc_t, f) < 4096 ? 1 : -1]))   // a load's reach

dyn_stats_t dyn_stats; bool dyn_clocks;

typedef struct { uint32_t pc, next; uint32_t *entry, *out; uint16_t len; bool dead; } block_t;
typedef struct { uint32_t *site, target, next; } link_t;

static uint32_t *code, *cp, *code_start, *leave, *dispatch, *load[3], *store[3];
static block_t *blocks; static uint32_t nblocks, hash[HASH];
static link_t *links; static uint32_t nlinks, caplinks, link_hash[HASH];     // jumps waiting for their target
static struct { uint32_t pc; uint32_t *entry; } fast[FAST];
static uint8_t *ram_host;
static uint8_t page_state[PPC_RAM_SIZE >> 12];          // 0 plain, 1 translated and protected
static uint8_t page_hits[PPC_RAM_SIZE >> 12];           // writes to it while translated
static bool so_mode;                                    // XER.SO has been set: compares have to copy it
static void (*enter)(ppc_t *, uint32_t *);

// ---------------------------------------------------------------------------------------------- encoding
static inline void w(uint32_t i) { *cp++ = i; }
static int enc(uint32_t v) {
    for (int r = 0; r < 16; r++) { uint32_t x = r ? v << (2 * r) | v >> (32 - 2 * r) : v; if (x < 256) return r << 8 | (int)x; }
    return -1;
}
static void dpr(int c, int op, int s, int rd, int rn, int rm, int sh, int n) {
    w((uint32_t)c << 28 | (uint32_t)op << 21 | (uint32_t)s << 20 | (uint32_t)rn << 16 | (uint32_t)rd << 12 | (uint32_t)n << 7 | (uint32_t)sh << 5 | (uint32_t)rm);
}
static void dps(int op, int s, int rd, int rn, int rm, int sh, int rs) {        // shifted by a register
    w(0xe0000010u | (uint32_t)op << 21 | (uint32_t)s << 20 | (uint32_t)rn << 16 | (uint32_t)rd << 12 | (uint32_t)rs << 8 | (uint32_t)sh << 5 | (uint32_t)rm);
}
static void dpi(int c, int op, int s, int rd, int rn, int imm) {
    w((uint32_t)c << 28 | 0x02000000u | (uint32_t)op << 21 | (uint32_t)s << 20 | (uint32_t)rn << 16 | (uint32_t)rd << 12 | (uint32_t)imm);
}
static void op3(int op, int s, int rd, int rn, int rm) { dpr(C_AL, op, s, rd, rn, rm, LSL, 0); }
static void movr(int rd, int rm) { if (rd != rm) op3(MOV, 0, rd, 0, rm); }
static void movi(int rd, uint32_t v) {
    int e;
    if ((e = enc(v)) >= 0) dpi(C_AL, MOV, 0, rd, 0, e);
    else if ((e = enc(~v)) >= 0) dpi(C_AL, MVN, 0, rd, 0, e);
    else {
        w(0xe3000000u | (v & 0xf000) << 4 | (uint32_t)rd << 12 | (v & 0xfff));
        if (v >> 16) w(0xe3400000u | (v >> 28) << 16 | (uint32_t)rd << 12 | (v >> 16 & 0xfff));
    }
}
// rd = rn op v; add and sub swap for a negated value, and and bic for an inverted one. Uses r12 if v needs a register.
static void opi(int op, int s, int rd, int rn, uint32_t v) {
    int e;
    static const uint8_t other[16] = { [ADD] = SUB, [SUB] = ADD, [CMP] = CMN, [AND] = BIC };
    if ((e = enc(v)) >= 0) { dpi(C_AL, op, s, rd, rn, e); return; }
    if ((op == ADD || op == SUB || op == CMP) && (e = enc(0u - v)) >= 0) { dpi(C_AL, other[op], s, rd, rn, e); return; }
    if (op == AND && !s && (e = enc(~v)) >= 0) { dpi(C_AL, BIC, 0, rd, rn, e); return; }
    movi(R12, v); op3(op, s, rd, rn, R12);
}
static void ldst(int load, int byte, int rt, int rn, int off) {
    w(0xe5800000u | (uint32_t)byte << 22 | (uint32_t)load << 20 | (uint32_t)rn << 16 | (uint32_t)rt << 12 | (uint32_t)off);
}
static void ldr(int rt, int off) { ldst(1, 0, rt, ST, off); }
static void str(int rt, int off) { ldst(0, 0, rt, ST, off); }
static void branch(int c, uint32_t *to) { ptrdiff_t d = to - (cp + 2); w((uint32_t)c << 28 | 0x0a000000u | ((uint32_t)d & 0xffffff)); }
static void patch(uint32_t *site, uint32_t *to) { ptrdiff_t d = to - (site + 2); *site = (*site & 0xff000000u) | ((uint32_t)d & 0xffffff); }
static void ubfx(int rd, int rn, int lsb, int width) { w(0xe7e00050u | (uint32_t)(width - 1) << 16 | (uint32_t)rd << 12 | (uint32_t)lsb << 7 | (uint32_t)rn); }
static void bfi(int rd, int rn, int lsb, int width) { w(0xe7c00010u | (uint32_t)(lsb + width - 1) << 16 | (uint32_t)rd << 12 | (uint32_t)lsb << 7 | (uint32_t)rn); }
static void rev(int rd, int rm) { w(0xe6bf0f30u | (uint32_t)rd << 12 | (uint32_t)rm); }
static void rev16(int rd, int rm) { w(0xe6bf0fb0u | (uint32_t)rd << 12 | (uint32_t)rm); }
static void revsh(int rd, int rm) { w(0xe6ff0fb0u | (uint32_t)rd << 12 | (uint32_t)rm); }
static void bl(uint32_t *to) { w(0xeb000000u | ((uint32_t)(to - (cp + 2)) & 0xffffff)); }
static void call(uintptr_t f) { movi(R12, (uint32_t)f); w(0xe12fff30u | R12); }
static void cache_clear(uint32_t *a, uint32_t *b) { __builtin___clear_cache((char *)a, (char *)b); }

// --------------------------------------------------------------------------------------- translation state
enum { P_MEM, P_CMPS, P_CMPU, P_BITS };                 // where a CR field is
typedef struct { uint8_t kind, a, breg; uint32_t b; } pend_t;
typedef struct {
    int8_t host[32];                                    // PPC register to host register, -1 none
    int8_t guest[16];
    uint32_t dirty;
    pend_t cr[8];
} regs_t;
typedef struct { bool store, sign, up; int size, d, a, b; uint32_t imm; } mem_t;          // host registers; b -1: imm
typedef struct { enum { S_EXIT, S_LR, S_SLOW } kind; uint32_t *site, *resume, pc, insn; int done; mem_t m; regs_t g; } stub_t;

static regs_t g;
static uint32_t used[16], tick, pinned;
static stub_t stubs[MAX_LEN * 2]; static int nstubs;
static int blen;                                        // what the block takes of the budget; `done`: up to and with an instruction

static void regs_clear(void) { memset(g.host, -1, sizeof g.host); memset(g.guest, -1, sizeof g.guest); g.dirty = 0; }

static int alloc(int n) {
    int h = -1;
    for (int i = 1; i <= 8; i++) {
        if (pinned >> i & 1) continue;
        if (g.guest[i] < 0) { h = i; break; }
        if (h < 0 || used[i] < used[h]) h = i;
    }
    int old = g.guest[h];
    if (old >= 0) { if (g.dirty >> old & 1) str(h, 4 * old); g.dirty &= ~(1u << old); g.host[old] = -1; }
    g.guest[h] = (int8_t)n; g.host[n] = (int8_t)h;
    return h;
}
static int use(int h) { used[h] = ++tick; pinned |= 1u << h; return h; }
static int src(int n) {
    if (g.host[n] >= 0) return use(g.host[n]);
    int h = alloc(n); ldr(h, 4 * n); return use(h);
}

// a register's value outside the allocator
static int peek(const regs_t *q, int n, int scratch) { if (q->host[n] >= 0) return q->host[n]; ldr(scratch, 4 * n); return scratch; }
static void emit_cmp(const regs_t *q, const pend_t *p) {
    int a = peek(q, p->a, 0);
    if (p->breg) op3(CMP, 1, 0, a, peek(q, (int)p->b, R12)); else opi(CMP, 1, 0, a, p->b);
}
static void store_cr(const regs_t *q, int f) {          // uses r0 r12 lr
    const pend_t *p = &q->cr[f];
    if (p->kind == P_MEM) return;
    if (p->kind == P_BITS) ubfx(LR, peek(q, p->a, 0), 28 - 4 * f, 4);
    else {
        emit_cmp(q, p);
        dpi(C_AL, MOV, 0, LR, 0, 2);
        dpi(p->kind == P_CMPS ? C_LT : C_CC, MOV, 0, LR, 0, 8);
        dpi(p->kind == P_CMPS ? C_GT : C_HI, MOV, 0, LR, 0, 4);
        if (so_mode) { ldr(R12, OFF(so)); op3(ORR, 0, LR, LR, R12); }
    }
    ldst(0, 1, LR, ST, OFF(crf) + f);
}

// PPC register n is about to be written. The compares that still need it are stored first.
static int dst(int n) {
    for (int f = 0; f < 8; f++) {
        pend_t *p = &g.cr[f];
        if (p->kind != P_MEM && (p->a == n || (p->breg && p->b == (uint32_t)n))) { store_cr(&g, f); p->kind = P_MEM; }
    }
    int h = g.host[n] >= 0 ? g.host[n] : alloc(n);
    g.dirty |= 1u << n;
    return use(h);
}
static void writeback(const regs_t *q) { for (int n = 0; n < 32; n++) if (q->dirty >> n & 1) str(q->host[n], 4 * n); }
static void flush(const regs_t *q) { for (int f = 0; f < 8; f++) store_cr(q, f); writeback(q); }

static void add_link(uint32_t *site, uint32_t target) {
    if (nlinks >= caplinks) links = realloc(links, (caplinks = caplinks ? caplinks * 2 : 4096) * sizeof *links);
    uint32_t *h = &link_hash[target >> 2 & (HASH - 1)];
    links[nlinks] = (link_t){ site, target, *h }; *h = nlinks++;
}
static block_t *find(uint32_t pc) {
    for (uint32_t i = hash[pc >> 2 & (HASH - 1)]; i; i = blocks[i].next) if (blocks[i].pc == pc && !blocks[i].dead) return &blocks[i];
    return 0;
}
static void give_back(int done) { if (blen != done) dpi(C_AL, ADD, 0, BUD, BUD, blen - done); }
static void exit_to(uint32_t pc, int done) {            // the register state is already stored
    give_back(done);
    // two instructions whatever the value, the first of them replaced by a branch when the target exists
    uint32_t *site = cp;
    w(0xe3000000u | (pc & 0xf000) << 4 | (pc & 0xfff)); w(0xe3400000u | (pc >> 28) << 16 | (pc >> 16 & 0xfff));
    branch(C_AL, leave);
    block_t *b = find(pc);
    if (b) { *site = 0xea000000u; patch(site, b->entry); } else add_link(site, pc);
}
// what was called may have changed the budget: a timer that now ends earlier, or a wait to be cut short
static void take_budget(int done) { ldr(BUD, OFF(budget)); if (blen != done) dpi(C_AL, SUB, 0, BUD, BUD, blen - done); }
// ppc_exec for one instruction; the state is stored. pc is then in the state.
static void emit_exec(uint32_t pc, uint32_t insn, int done) {
    if (blen != done) dpi(C_AL, ADD, 0, 0, BUD, blen - done); else movr(0, BUD);
    str(0, OFF(budget));
    movi(0, pc); str(0, OFF(pc));
    movr(0, ST); movi(1, insn); call((uintptr_t)ppc_exec);
    take_budget(done);
}
static void check_pc(uint32_t next, int done) {         // an exception leaves the block
    ldr(0, OFF(pc)); movi(R12, next); op3(CMP, 1, 0, 0, R12);
    uint32_t *ok = cp; branch(C_EQ, cp);
    give_back(done); branch(C_AL, leave);
    patch(ok, cp);
}
static stub_t *add_stub(int kind, uint32_t pc, int done) {
    stub_t *t = &stubs[nstubs++];
    t->kind = kind; t->site = cp; t->pc = pc; t->done = done; t->g = g;
    return t;
}

static void fallback(uint32_t pc, uint32_t insn, int done, bool end) {
    flush(&g); regs_clear(); for (int f = 0; f < 8; f++) g.cr[f].kind = P_MEM;
    emit_exec(pc, insn, done);
    if (end) { ldr(0, OFF(pc)); give_back(done); branch(C_AL, leave); } else check_pc(pc + 4, done);
}

// ----------------------------------------------------------------------------------------- classification
enum { K_NORMAL, K_BRANCH_END, K_SLOW, K_SLOW_END };
static int spr_of(uint32_t i) { return (int)((i >> 6 & 0x3e0) | (i >> 16 & 31)); }
static int classify(uint32_t i) {
    int op = i >> 26, xo = i >> 1 & 0x3ff, bo = i >> 21 & 31;
    switch (op) {
    case 33: case 35: case 41: case 43: if (bo == (int)(i >> 16 & 31)) return K_SLOW;      // rD = rA with update
        return K_NORMAL;
    case 7: case 8: case 10: case 11: case 12: case 13: case 14: case 15: case 20: case 21:
    case 24: case 25: case 26: case 27: case 28: case 29:
    case 32: case 34: case 36: case 37: case 38: case 39: case 40: case 42: case 44: case 45:
        return K_NORMAL;
    case 3: case 23: case 46: case 47: return K_SLOW;
    case 16:
        if ((i & 1) || !(bo & 20)) return K_SLOW_END;
        return (bo & 20) == 20 ? K_BRANCH_END : K_NORMAL;
    case 18: return K_BRANCH_END;
    case 19:
        if (xo == 16) { if (!(bo & 4)) return K_SLOW_END; return bo & 16 ? K_BRANCH_END : i & 1 ? K_SLOW_END : K_NORMAL; }
        if (xo == 528) return bo & 16 ? K_BRANCH_END : K_SLOW_END;
        if (xo == 150) return K_BRANCH_END;
        return xo == 50 || xo == 51 ? K_SLOW_END : K_SLOW;
    case 31: break;
    default: return K_SLOW_END;
    }
    switch (xo) {
    case 0: case 32: case 24: case 536: case 26: case 28: case 60: case 124: case 284: case 316: case 412: case 444: case 476:
    case 922: case 954: case 792: case 824: case 144:
    case 55: case 119: case 311: case 375: if (bo == (int)(i >> 16 & 31)) return K_SLOW;
        return K_NORMAL;
    case 23: case 87: case 279: case 343:
    case 151: case 183: case 215: case 247: case 407: case 439:
    case 8: case 10: case 136: case 138: case 200: case 202: case 234: case 40: case 266: case 104: case 11: case 75: case 235:
        return K_NORMAL;
    case 339: case 467: { int n = spr_of(i); if (n == 8 || n == 9) return K_NORMAL; return xo == 339 ? K_SLOW : K_SLOW_END; }
    case 86: case 470: case 54: case 278: case 246: case 598: case 854: return K_NORMAL;
    case 4: case 19: case 83: case 323: case 459: case 491: case 597: case 533: case 725: case 661: case 1014:
    case 534: case 662: case 790: case 918: case 20: case 150: case 486: case 998: return K_SLOW;
    }
    return K_SLOW_END;                                  // MSR, DCR and SPR writes, overflow forms, illegal ones
}

// what an instruction does with CA: 1 reads, 2 writes, 4 may leave the block
static int ca_use(uint32_t i) {
    int k = classify(i), op = i >> 26, xo = i >> 1 & 0x3ff;
    if (k != K_NORMAL) return 5;
    if (op == 8 || op == 12 || op == 13) return 2;
    if (op == 16 || op == 19 || (op >= 32 && op <= 45)) return 4;
    if (op != 31) return 0;
    switch (xo) {
    case 8: case 10: case 792: case 824: return 2;
    case 136: case 138: case 200: case 202: case 234: return 3;
    case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375:
    case 151: case 183: case 215: case 247: case 407: case 439: return 4;
    }
    return 0;
}

// ------------------------------------------------------------------------------------------- instructions
static void ca_store(void) {                            // the host carry to CA
    dpi(C_CS, MOV, 0, R12, 0, 1); dpi(C_CC, MOV, 0, R12, 0, 0); str(R12, OFF(ca));
}
static void ca_load(void) { ldr(R12, OFF(ca)); dpi(C_AL, CMP, 1, 0, R12, 1); }
static void record(uint32_t i, int n) { if (i & 1) g.cr[0] = (pend_t){ P_CMPS, (uint8_t)n, 0, 0 }; }
static void drop0(uint32_t i) { if (i & 1) g.cr[0].kind = P_MEM; }      // overwritten by this instruction

static uint32_t mask32(int b, int e) { uint32_t m = 0xffffffffu >> b, n = ~(0xffffffffu >> e >> 1); return b <= e ? m & n : m | n; }

static void rlwinm(int d, int s, int sh, int mb, int me) {
    int lsb = (32 - sh) & 31;
    if (mb == 0 && me == 31) { if (sh) dpr(C_AL, MOV, 0, d, 0, s, ROR, lsb); else movr(d, s); return; }
    if (me == 31 && lsb + 32 - mb <= 32 && mb) { if (lsb + 32 - mb == 32 && lsb) dpr(C_AL, MOV, 0, d, 0, s, LSR, lsb); else ubfx(d, s, lsb, 32 - mb); return; }
    if (mb == 0 && me == 31 - sh) { dpr(C_AL, MOV, 0, d, 0, s, LSL, sh); return; }
    uint32_t m = mask32(mb, me);
    int e = enc(m), n = enc(~m);
    if (e < 0 && n < 0) { movi(R12, m); dpr(C_AL, AND, 0, d, R12, s, sh ? ROR : LSL, lsb); return; }
    if (sh) { dpr(C_AL, MOV, 0, d, 0, s, ROR, lsb); s = d; }
    if (e >= 0) dpi(C_AL, AND, 0, d, s, e); else dpi(C_AL, BIC, 0, d, s, n);
}

// size 0 1 2; the address is a register plus a register or a constant
static void memory(uint32_t pc, uint32_t i, int done, bool store, int size, bool sign, bool up, int rd, int ra, int rb, uint32_t imm) {
    int d, a = -1, b = -1;
    if (ra || up) a = src(ra);
    if (rb >= 0) b = src(rb);
    if (store) d = src(rd);
    uint32_t dirty = g.dirty;
    if (up) dst(ra);
    if (!store) d = dst(rd);
    // the address without its top bit, into r0
    if (rb >= 0) { if (a >= 0) op3(ADD, 0, 0, a, b); else movr(0, b); }
    else if (a < 0) movi(0, imm);
    else if (imm) {
        if (enc(imm) < 0 && enc(0u - imm) < 0) {        // 16 bits: two immediates always do
            uint32_t v = (int32_t)imm < 0 ? 0u - imm : imm; int op = (int32_t)imm < 0 ? SUB : ADD;
            dpi(C_AL, op, 0, 0, a, enc(v & 0xff00)); dpi(C_AL, op, 0, 0, 0, enc(v & 0xff));
        } else opi(ADD, 0, 0, a, imm);
    } else movr(0, a);
    dpi(C_AL, BIC, 0, 0, 0, enc(0x80000000u));
    // low address bits rotate to the top, so one unsigned compare tests range and alignment
    if (size) { movi(R12, PPC_RAM_SIZE >> size); dpr(C_AL, CMP, 1, 0, R12, 0, ROR, size); }
    else dpi(C_AL, CMP, 1, 0, 0, enc(PPC_RAM_SIZE));
    stub_t *t = add_stub(S_SLOW, pc, done);
    t->insn = i; t->m = (mem_t){ store, sign, up, size, d, a, rb >= 0 ? b : -1, imm }; t->g.dirty = dirty; for (int n = 0; n < 32; n++) if (g.host[n] < 0) t->g.dirty &= ~(1u << n);
    branch(size ? C_LS : C_CS, cp);
    uint32_t rn = (uint32_t)RAM << 16;
    if (up && !store && rb == rd) { op3(ADD, 0, LR, a, b); b = -2; }    // the load is about to replace the index
    if (store) {
        int v = d;
        if (size == 2) { rev(R12, d); v = R12; } else if (size == 1) { rev16(R12, d); v = R12; }
        w((size == 1 ? 0xe18000b0u : size == 0 ? 0xe7c00000u : 0xe7800000u) | rn | (uint32_t)v << 12);
    } else {
        w((size == 1 ? 0xe19000b0u : size == 0 ? 0xe7d00000u : 0xe7900000u) | rn | (uint32_t)d << 12);
        if (size == 2) rev(d, d); else if (size == 1) { if (sign) revsh(d, d); else rev16(d, d); }
    }
    if (up) { if (b == -2) movr(a, LR); else if (rb >= 0) op3(ADD, 0, a, a, b); else opi(ADD, 0, a, a, imm); }
    t->resume = cp;
}

// the host condition for a CR bit being set; -1 if it never is
static int cr_test(int bi) {
    pend_t *p = &g.cr[bi >> 2]; int bit = bi & 3;
    if (p->kind == P_BITS) { dpi(C_AL, TST, 1, 0, peek(&g, p->a, 0), enc(1u << (31 - bi))); return C_NE; }
    if (p->kind != P_MEM && !(bit == 3 && so_mode)) {
        if (bit == 3) return -1;
        emit_cmp(&g, p);
        return bit == 2 ? C_EQ : p->kind == P_CMPS ? (bit ? C_GT : C_LT) : (bit ? C_HI : C_CC);
    }
    if (p->kind != P_MEM) { store_cr(&g, bi >> 2); p->kind = P_MEM; }
    ldst(1, 1, 0, ST, OFF(crf) + (bi >> 2)); dpi(C_AL, TST, 1, 0, 0, 8 >> bit);
    return C_NE;
}

static void alu31(uint32_t i, bool ca) {
    int d = i >> 21 & 31, a = i >> 16 & 31, b = i >> 11 & 31, xo = i >> 1 & 0x3ff, s, x, y, h;
    switch (xo) {
    case 0: case 32: g.cr[d >> 2] = (pend_t){ xo ? P_CMPU : P_CMPS, (uint8_t)a, 1, (uint32_t)b }; return;
    case 144: for (int f = 0; f < 8; f++) if (i >> (19 - f) & 1) g.cr[f] = (pend_t){ P_BITS, (uint8_t)d, 0, 0 }; return;
    case 339: h = dst(d); ldr(h, spr_of(i) == 8 ? OFF(lr) : OFF(ctr)); return;
    case 467: str(src(d), spr_of(i) == 8 ? OFF(lr) : OFF(ctr)); return;
    case 86: case 470: case 54: case 278: case 246: case 598: case 854: return;
    }
    drop0(i);
    switch (xo) {                                       // rA = rS op rB
    case 24: case 536: case 28: case 60: case 124: case 284: case 316: case 412: case 444: case 476:
        s = src(d); y = src(b); h = dst(a);
        switch (xo) {
        case 24: case 536: dpi(C_AL, AND, 0, R12, y, 63); dps(MOV, 0, h, 0, s, xo == 24 ? LSL : LSR, R12); break;
        case 28: op3(AND, 0, h, s, y); break;
        case 60: op3(BIC, 0, h, s, y); break;
        case 316: op3(EOR, 0, h, s, y); break;
        case 444: if (s == y) movr(h, s); else op3(ORR, 0, h, s, y); break;
        case 412: op3(MVN, 0, R12, 0, y); op3(ORR, 0, h, s, R12); break;
        case 124: op3(ORR, 0, h, s, y); op3(MVN, 0, h, 0, h); break;
        case 476: op3(AND, 0, h, s, y); op3(MVN, 0, h, 0, h); break;
        case 284: op3(EOR, 0, h, s, y); op3(MVN, 0, h, 0, h); break;
        }
        record(i, a); return;
    case 26: s = src(d); h = dst(a); w(0xe16f0f10u | (uint32_t)h << 12 | (uint32_t)s); record(i, a); return;
    case 922: s = src(d); h = dst(a); w(0xe6bf0070u | (uint32_t)h << 12 | (uint32_t)s); record(i, a); return;
    case 954: s = src(d); h = dst(a); w(0xe6af0070u | (uint32_t)h << 12 | (uint32_t)s); record(i, a); return;
    case 792:                                           // CA: negative, and ones shifted out
        s = src(d); y = src(b); h = dst(a); dpi(C_AL, AND, 0, R12, y, 63);
        if (ca) {
            dps(MOV, 0, 0, 0, s, ASR, R12); dps(MOV, 0, LR, 0, 0, LSL, R12);    // shifted back, the same only if none were
            op3(TEQ, 1, 0, LR, s); dpi(C_NE, MOV, 0, LR, 0, 1); dpi(C_EQ, MOV, 0, LR, 0, 0);
            dpr(C_AL, AND, 0, LR, LR, s, LSR, 31); str(LR, OFF(ca)); movr(h, 0);
        } else dps(MOV, 0, h, 0, s, ASR, R12);
        record(i, a); return;
    case 824:
        s = src(d); h = dst(a);
        if (ca) {
            if (b) { dpr(C_AL, MOV, 1, R12, 0, s, LSL, 32 - b); dpi(C_NE, MOV, 0, R12, 0, 1); dpr(C_AL, AND, 0, R12, R12, s, LSR, 31); }
            else dpi(C_AL, MOV, 0, R12, 0, 0);
            str(R12, OFF(ca));
        }
        if (b) dpr(C_AL, MOV, 0, h, 0, s, ASR, b); else movr(h, s);
        record(i, a); return;
    }
    x = src(a);
    switch (xo) {                                       // rD = rA op rB
    case 104: h = dst(d); dpi(C_AL, RSB, 0, h, x, 0); break;
    case 200: h = dst(d); ca_load(); dpi(C_AL, RSC, 1, h, x, 0); break;
    case 202: h = dst(d); ca_load(); dpi(C_AL, ADC, 1, h, x, 0); break;
    case 234: h = dst(d); ca_load(); dpi(C_AL, SBC, 1, h, x, 0); break;
    default:
        y = src(b);
        switch (xo) {
        case 8:   h = dst(d); op3(SUB, ca, h, y, x); break;
        case 40:  h = dst(d); op3(SUB, 0, h, y, x); break;
        case 10:  h = dst(d); op3(ADD, ca, h, x, y); break;
        case 266: h = dst(d); op3(ADD, 0, h, x, y); break;
        case 136: h = dst(d); ca_load(); op3(SBC, 1, h, y, x); break;
        case 138: h = dst(d); ca_load(); op3(ADC, 1, h, x, y); break;
        case 235: h = dst(d); w(0xe0000090u | (uint32_t)h << 16 | (uint32_t)y << 8 | (uint32_t)x); break;
        default:  h = dst(d);                           // 11 unsigned, 75 signed high half
            w((xo == 11 ? 0xe0800090u : 0xe0c00090u) | (uint32_t)h << 16 | (uint32_t)R12 << 12 | (uint32_t)y << 8 | (uint32_t)x); break;
        }
    }
    if (ca && (xo == 8 || xo == 10 || xo == 136 || xo == 138 || xo == 200 || xo == 202 || xo == 234)) ca_store();
    record(i, d);
}

static void normal(uint32_t pc, uint32_t i, int done, bool ca) {
    int op = i >> 26, d = i >> 21 & 31, a = i >> 16 & 31, b = i >> 11 & 31, xo = i >> 1 & 0x3ff, h, s, x;
    uint32_t simm = (uint32_t)(int16_t)i, uimm = i & 0xffff;
    switch (op) {
    case 7: x = src(a); h = dst(d); movi(R12, simm); w(0xe0000090u | (uint32_t)h << 16 | (uint32_t)R12 << 8 | (uint32_t)x); return;
    case 8: x = src(a); h = dst(d);
        if (enc(simm) >= 0) dpi(C_AL, RSB, ca, h, x, enc(simm)); else { movi(R12, simm); op3(SUB, ca, h, R12, x); }
        if (ca) ca_store();
        return;
    case 10: g.cr[d >> 2] = (pend_t){ P_CMPU, (uint8_t)a, 0, uimm }; return;
    case 11: g.cr[d >> 2] = (pend_t){ P_CMPS, (uint8_t)a, 0, simm }; return;
    case 12: case 13:
        if (op == 13) g.cr[0].kind = P_MEM;
        x = src(a); h = dst(d); opi(ADD, ca, h, x, simm);
        if (ca) ca_store();
        if (op == 13) g.cr[0] = (pend_t){ P_CMPS, (uint8_t)d, 0, 0 };
        return;
    case 14: case 15: { uint32_t v = op == 15 ? uimm << 16 : simm;
        if (!a) movi(dst(d), v); else { x = src(a); h = dst(d); if (v) opi(ADD, 0, h, x, v); else movr(h, x); }
        return; }
    case 20: {
        int mb = i >> 6 & 31, me = i >> 1 & 31, sh = b;
        drop0(i); s = src(d); src(a); h = dst(a);
        if (mb <= me) {
            int lsb = 31 - me, width = me - mb + 1, rot = (32 - sh + lsb) & 31;
            if (rot) { dpr(C_AL, MOV, 0, 0, 0, s, ROR, rot); s = 0; }
            if (width == 32) movr(h, s); else bfi(h, s, lsb, width);
        } else {
            uint32_t m = mask32(mb, me);
            movi(R12, m); dpr(C_AL, AND, 0, 0, R12, s, sh ? ROR : LSL, (32 - sh) & 31);
            op3(BIC, 0, h, h, R12); op3(ORR, 0, h, h, 0);
        }
        record(i, a); return; }
    case 21: drop0(i); s = src(d); h = dst(a); rlwinm(h, s, b, i >> 6 & 31, i >> 1 & 31); record(i, a); return;
    case 24: case 25: case 26: case 27: { uint32_t v = op & 1 ? uimm << 16 : uimm;
        s = src(d); h = dst(a); if (v) opi(op < 26 ? ORR : EOR, 0, h, s, v); else movr(h, s); return; }
    case 28: case 29:
        g.cr[0].kind = P_MEM; s = src(d); h = dst(a); opi(AND, 0, h, s, op == 29 ? uimm << 16 : uimm);
        g.cr[0] = (pend_t){ P_CMPS, (uint8_t)a, 0, 0 }; return;
    case 16: {
        uint32_t to = (i & 2 ? 0 : pc) + (uint32_t)(int16_t)(i & 0xfffc);
        int c;
        if (!(d & 4)) { ldr(0, OFF(ctr)); dpi(C_AL, SUB, 1, 0, 0, 1); str(0, OFF(ctr)); c = d & 2 ? C_EQ : C_NE; }
        else {
            c = cr_test(a);
            if (c < 0) { if (d & 8) return; c = C_AL; } else if (!(d & 8)) c ^= 1;
        }
        add_stub(S_EXIT, to, done); branch(c, cp); return; }
    case 19: {
        int c = cr_test(a);
        if (c < 0) { if (d & 8) return; c = C_AL; } else if (!(d & 8)) c ^= 1;
        add_stub(S_LR, 0, done); branch(c, cp); return; }
    case 31: break;
    default: {
        static const uint8_t size[14] = { 2, 2, 0, 0, 2, 2, 0, 0, 1, 1, 1, 1, 1, 1 };
        memory(pc, i, done, (op >= 36 && op <= 39) || op >= 44, size[op - 32], op == 42 || op == 43, op & 1, d, a, -1, simm);
        return; }
    }
    switch (xo) {
    case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375: case 151: case 183: case 215: case 247: case 407: case 439:
        memory(pc, i, done, (xo & 0x80) != 0, xo == 87 || xo == 119 || xo == 215 || xo == 247 ? 0 : xo >= 279 ? 1 : 2,
               xo == 343 || xo == 375, (xo & 0x20) != 0, d, a, b, 0);
        return;
    }
    alu31(i, ca);
}

static void branch_end(uint32_t pc, uint32_t i, int done) {
    int op = i >> 26, xo = i >> 1 & 0x3ff;
    flush(&g);
    if (op == 19 && xo == 150) { exit_to(pc + 4, done); return; }
    if (op == 18 || op == 16) {
        uint32_t to = (i & 2 ? 0 : pc) + (op == 18 ? (uint32_t)((int32_t)(i << 6) >> 6 & ~3) : (uint32_t)(int16_t)(i & 0xfffc));
        if (i & 1) { movi(0, pc + 4); str(0, OFF(lr)); }
        exit_to(to, done); return;
    }
    ldr(0, xo == 16 ? OFF(lr) : OFF(ctr));
    if (i & 1) { movi(R12, pc + 4); str(R12, OFF(lr)); }
    dpi(C_AL, BIC, 0, 0, 0, 3);
    give_back(done); branch(C_AL, dispatch);
}

// r0 is the address; not RAM, or misaligned, which always ends in an exception
static void emit_slow(stub_t *t) {
    const mem_t *m = &t->m; uint32_t *bad = cp;
    if (m->size) { dpi(C_AL, TST, 1, 0, 0, (1 << m->size) - 1); bad = cp; branch(C_NE, cp); }
    if (blen != t->done) dpi(C_AL, ADD, 0, R12, BUD, blen - t->done); else movr(R12, BUD);
    str(R12, OFF(budget));
    if (m->store) { movr(R12, m->d); bl(store[m->size]); } else bl(load[m->size]);
    take_budget(t->done);
    if (m->up) { if (m->b >= 0) op3(ADD, 0, m->a, m->a, m->b); else opi(ADD, 0, m->a, m->a, m->imm); }
    if (!m->store) { if (m->sign) w(0xe6bf0070u | (uint32_t)m->d << 12); else movr(m->d, 0); }
    branch(C_AL, t->resume);
    if (!m->size) return;
    patch(bad, cp); flush(&t->g); emit_exec(t->pc, t->insn, t->done);
    ldr(0, OFF(pc)); give_back(t->done); branch(C_AL, leave);
}

static void emit_stub(stub_t *t) {
    patch(t->site, cp);
    if (t->kind == S_SLOW) { emit_slow(t); return; }
    flush(&t->g);
    if (t->kind == S_EXIT) { exit_to(t->pc, t->done); return; }
    ldr(0, OFF(lr)); dpi(C_AL, BIC, 0, 0, 0, 3); give_back(t->done); branch(C_AL, dispatch);
}

// ------------------------------------------------------------------------------------------------- blocks
static void flush_all(void) {
    cp = code_start; nblocks = nlinks = 1; memset(hash, 0, sizeof hash); memset(link_hash, 0, sizeof link_hash); memset(fast, 0xff, sizeof fast);
    for (uint32_t p = 0; p < PPC_RAM_SIZE >> 12; p++)
        if (page_state[p]) { page_state[p] = 0; mprotect(ram_host + (p << 12), 4096, PROT_READ | PROT_WRITE); }
    dyn_stats.flushes++;
}

static block_t *translate(ppc_t *s, uint32_t pc) {
    uint32_t phys = pc & 0x7fffffff;
    if (phys < PPC_RAM_SIZE && page_hits[phys >> 12] > 8) return 0;     // code and data share it
    if (nblocks == MAX_BLOCKS || cp > code + CODE_SIZE / 4 - 32768) flush_all();

    uint32_t in[MAX_LEN]; int n = 0, sum = 0, done[MAX_LEN];
    do {
        in[n] = ppc_fetch(s, pc + 4 * (uint32_t)n);
        int k = classify(in[n]), c = dyn_clocks ? ppc_clocks(in[n], n ? in[n - 1] : 0) : 1;
        if (sum + c > 255) break;                       // an immediate
        done[n++] = sum += c; if (k == K_BRANCH_END || k == K_SLOW_END) break;
    } while (n < MAX_LEN && ((pc + 4 * (uint32_t)n) & 0xfff));
    if (!sum) done[n - 1] = sum = 1;
    blen = sum;
    bool ca[MAX_LEN], need = true;
    for (int k = n - 1; k >= 0; k--) {
        int u = ca_use(in[k]);
        ca[k] = need;
        if (u & 2) need = false;
        if (u & 5) need = true;
    }

    block_t *b = &blocks[nblocks]; uint32_t *start = cp;
    regs_clear(); memset(g.cr, 0, sizeof g.cr); nstubs = 0;
    dpi(C_AL, SUB, 1, BUD, BUD, blen);
    uint32_t *out = cp; branch(C_LT, cp);
    if (s->idle && pc == s->idle_pc) {
        dpi(C_AL, ADD, 0, 0, BUD, blen); str(0, OFF(budget)); movr(0, ST); call((uintptr_t)s->idle); take_budget(0);
    }
    bool ended = false;
    for (int k = 0; k < n; k++) {
        uint32_t a = pc + 4 * (uint32_t)k; pinned = 0;
        switch (classify(in[k])) {
        case K_NORMAL: normal(a, in[k], done[k], ca[k]); break;
        case K_SLOW: fallback(a, in[k], done[k], false); break;
        case K_SLOW_END: fallback(a, in[k], done[k], true); ended = true; break;
        case K_BRANCH_END: branch_end(a, in[k], done[k]); ended = true; break;
        }
    }
    if (!ended) { flush(&g); exit_to(pc + 4 * (uint32_t)n, blen); }
    for (int k = 0; k < nstubs; k++) emit_stub(&stubs[k]);
    patch(out, cp);
    dpi(C_AL, ADD, 0, BUD, BUD, blen);
    b->out = cp; movi(0, pc); branch(C_AL, leave);

    b->pc = pc; b->entry = start; b->len = (uint16_t)blen; b->dead = false;
    b->next = hash[pc >> 2 & (HASH - 1)]; hash[pc >> 2 & (HASH - 1)] = nblocks++;
    for (uint32_t *k = &link_hash[pc >> 2 & (HASH - 1)]; *k;) {
        link_t *l = &links[*k];
        if (l->target != pc) { k = &l->next; continue; }
        *l->site = 0xea000000u; patch(l->site, start); cache_clear(l->site, l->site + 1);
        *k = l->next;
    }
    cache_clear(start, cp);
    if (phys < PPC_RAM_SIZE && !page_state[phys >> 12]) {
        page_state[phys >> 12] = 1; mprotect(ram_host + (phys & ~0xfffu), 4096, PROT_READ);
    }
    dyn_stats.blocks++; dyn_stats.insns += (uint32_t)n; dyn_stats.code_bytes += (uint32_t)((cp - start) * 4);
    return b;
}

// a write to a translated page: its blocks go, and jumps already linked to them leave through `out`
static void fault(int sig, siginfo_t *si, void *ctx) {
    (void)ctx;
    uintptr_t off = (uintptr_t)si->si_addr - (uintptr_t)ram_host;
    uint32_t page = (uint32_t)(off >> 12);
    if (off >= PPC_RAM_SIZE || !page_state[page]) { signal(sig, SIG_DFL); return; }
    for (uint32_t k = 1; k < nblocks; k++) {
        block_t *b = &blocks[k];
        if (b->dead || (b->pc & 0x7fffffff) >> 12 != page) continue;
        b->dead = true; *b->entry = 0xea000000u; patch(b->entry, b->out); cache_clear(b->entry, b->entry + 1);
    }
    memset(fast, 0xff, sizeof fast);
    page_state[page] = 0; if (page_hits[page] < 255) page_hits[page]++;
    mprotect(ram_host + (page << 12), 4096, PROT_READ | PROT_WRITE);
    dyn_stats.page_faults++;
}

uint8_t *dyn_alloc_ram(void) {
    uint8_t *p = mmap(0, PPC_RAM_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) { perror("mmap"); exit(1); }
    return ram_host = p;
}

// Address in r0 without its top bit, aligned and not RAM. A load returns in r0, a store takes r12; r1-r11 are kept.
static void emit_access(int size) {
    static uint32_t (*const rd[3])(ppc_t *, uint32_t) = { ppc_rd8, ppc_rd16, ppc_rd32 };
    static void (*const wr[3])(ppc_t *, uint32_t, uint32_t) = { ppc_wr8, ppc_wr16, ppc_wr32 };
    static const uint32_t op[3] = { 0xe7d0000c, 0xe19000bc, 0xe790000c };       // r0 = [r0, r12]
    load[size] = cp;
    dpi(C_AL, SUB, 0, R12, 0, enc(0x7e000000)); dpi(C_AL, CMP, 1, 0, R12, enc(0x800000));
    uint32_t *other = cp; branch(C_CS, cp);
    ldr(0, OFF(data)); uint32_t *get = cp; w(op[size]);
    if (size == 2) rev(0, 0); else if (size == 1) rev16(0, 0);
    w(0xe12fff1e);
    patch(other, cp); dpi(C_AL, SUB, 0, R12, R12, enc(0x1c00000)); dpi(C_AL, CMP, 1, 0, R12, enc(0x400000));   // the top mirror of the program ROM
    uint32_t *device = cp; branch(C_CS, cp);
    ldr(0, OFF(prg_mask)); dpr(C_AL, AND, 0, R12, R12, 0, LSL, 0); ldr(0, OFF(prg)); branch(C_AL, get);
    patch(device, cp);
    w(0xe92d400e); movr(1, 0); movr(0, ST); call((uintptr_t)rd[size]); w(0xe8bd800e);
    store[size] = cp;
    w(0xe92d400e); movr(1, 0); movr(2, R12); movr(0, ST); call((uintptr_t)wr[size]); w(0xe8bd800e);
}

void dyn_init(void) {
    code = mmap(0, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (code == MAP_FAILED) { perror("mmap"); exit(1); }
    blocks = calloc(MAX_BLOCKS, sizeof *blocks);
    cp = code;
    enter = (void (*)(ppc_t *, uint32_t *))(uintptr_t)cp;
    w(0xe92d4ff8);                                      // push {r3-r11, lr}
    movr(ST, 0); ldr(RAM, OFF(ram)); ldr(BUD, OFF(budget)); w(0xe12fff11);
    dispatch = cp;                                      // to the PPC address in r0
    movi(LR, (uint32_t)(uintptr_t)fast); ubfx(R12, 0, 2, 12); dpr(C_AL, ADD, 0, LR, LR, R12, LSL, 3);
    ldst(1, 0, R12, LR, 0); op3(CMP, 1, 0, R12, 0); w(0x05900000u | (uint32_t)LR << 16 | (uint32_t)PC << 12 | 4);
    leave = cp;
    str(0, OFF(pc)); str(BUD, OFF(budget)); w(0xe8bd8ff8);
    for (int k = 0; k < 3; k++) emit_access(k);
    cache_clear(code, cp); code_start = cp; nblocks = nlinks = 1; memset(fast, 0xff, sizeof fast);
    struct sigaction sa = { .sa_sigaction = fault, .sa_flags = SA_SIGINFO }; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
}

void dyn_reset(void) { flush_all(); so_mode = false; memset(page_hits, 0, sizeof page_hits); }

void dyn_run(ppc_t *s, int32_t n) {
    s->budget = n; bool tail = false;                   // the next block no longer fits: what is left is not worth translating
    while (s->budget > 0) {
        if (s->so && !so_mode) { so_mode = true; flush_all(); }
        if (ppc_irq_pending(s)) ppc_take_irq(s);
        block_t *b = find(s->pc);
        if (!b && !tail) b = translate(s, s->pc);
        if (!b || s->budget < b->len) {
            if (b) tail = true;
            static uint32_t last, before; uint32_t pc = s->pc, i = ppc_fetch(s, pc); int c = dyn_clocks ? ppc_clocks(i, pc == last + 4 ? before : 0) : 1;
            s->budget -= c; last = pc; before = i; ppc_exec(s, i); if (!c && s->pc == pc) s->budget--;
            dyn_stats.interpreted++; continue;
        }
        fast[s->pc >> 2 & (FAST - 1)].pc = s->pc; fast[s->pc >> 2 & (FAST - 1)].entry = b->entry;
        dyn_stats.entries++;
        enter(s, b->entry);
    }
}
