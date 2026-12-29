// SPDX-License-Identifier: GPL-3.0-or-later
// PPC403GA interpreter: the reference for the dynarec, and its fallback for rare instructions.
// Where MAME differs from IBM's manual, MAME is followed ("MAME:").
#include "ppc.h"
#include <stddef.h>
#include <string.h>

enum { MSR_WE = 0x40000, MSR_CE = 0x20000, MSR_EE = 0x8000, MSR_PR = 0x4000, MSR_DE = 0x200, MSR_PE = 8, MSR_PX = 4 };
enum { TCR_PIE = 0x04000000, TCR_FIE = 0x00800000, TCR_WRC = 0x30000000 };
enum { TSR_WIS = 0x40000000, TSR_PIS = 0x08000000, TSR_FIS = 0x04000000 };

// ------------------------------------------------------------------------------------------ memory
static inline uint32_t be32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static inline uint32_t be16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return __builtin_bswap16(v); }

static const uint8_t *rom(const ppc_t *s, uint32_t a) {
    if (a >= 0x7f000000 && (a < 0x7f400000 || a >= 0x7fc00000)) return s->prg + (a & s->prg_mask);
    if (a >= 0x7e000000 && a < 0x7e800000) return s->data + (a & 0x7fffff);
    return 0;
}

uint32_t ppc_rd32(ppc_t *s, uint32_t a) {
    a &= 0x7ffffffc;
    if (a < PPC_RAM_SIZE) return be32(s->ram + a);
    const uint8_t *p = rom(s, a);
    return p ? be32(p) : a >= 0x7f000000 ? 0 : s->io_read(s, a, 0xffffffff);
}
uint32_t ppc_rd16(ppc_t *s, uint32_t a) {
    a &= 0x7ffffffe;
    if (a < PPC_RAM_SIZE) return be16(s->ram + a);
    const uint8_t *p = rom(s, a);
    if (p) return be16(p);
    int sh = a & 2 ? 0 : 16;
    return a >= 0x7f000000 ? 0 : s->io_read(s, a & ~3u, 0xffffu << sh) >> sh & 0xffff;
}
uint32_t ppc_rd8(ppc_t *s, uint32_t a) {
    a &= 0x7fffffff;
    if (a < PPC_RAM_SIZE) return s->ram[a];
    const uint8_t *p = rom(s, a);
    if (p) return *p;
    int sh = 24 - 8 * (a & 3);
    return a >= 0x7f000000 ? 0 : s->io_read(s, a & ~3u, 0xffu << sh) >> sh & 0xff;
}
static inline bool is_rom(uint32_t a) { return a >= 0x7f000000 || (a >= 0x7e000000 && a < 0x7e800000); }
void ppc_wr32(ppc_t *s, uint32_t a, uint32_t v) {
    a &= 0x7ffffffc;
    if (a < PPC_RAM_SIZE) { v = __builtin_bswap32(v); memcpy(s->ram + a, &v, 4); }
    else if (!is_rom(a)) s->io_write(s, a, v, 0xffffffff);
}
void ppc_wr16(ppc_t *s, uint32_t a, uint32_t v) {
    a &= 0x7ffffffe;
    if (a < PPC_RAM_SIZE) { uint16_t h = __builtin_bswap16((uint16_t)v); memcpy(s->ram + a, &h, 2); }
    else if (!is_rom(a)) { int sh = a & 2 ? 0 : 16; s->io_write(s, a & ~3u, (v & 0xffff) << sh, 0xffffu << sh); }
}
void ppc_wr8(ppc_t *s, uint32_t a, uint32_t v) {
    a &= 0x7fffffff;
    if (a < PPC_RAM_SIZE) s->ram[a] = (uint8_t)v;
    else if (!is_rom(a)) { int sh = 24 - 8 * (a & 3); s->io_write(s, a & ~3u, (v & 0xff) << sh, 0xffu << sh); }
}
uint32_t ppc_fetch(const ppc_t *s, uint32_t a) {
    a &= 0x7ffffffc;
    if (a < PPC_RAM_SIZE) return be32(s->ram + a);
    const uint8_t *p = rom(s, a);
    return p ? be32(p) : 0;
}

// --------------------------------------------------------------------------------------- registers
uint32_t ppc_get_cr(const ppc_t *s) { uint32_t v = 0; for (int i = 0; i < 8; i++) v = v << 4 | s->crf[i]; return v; }
void ppc_set_cr(ppc_t *s, uint32_t v) { for (int i = 7; i >= 0; i--, v >>= 4) s->crf[i] = v & 15; }
uint32_t ppc_get_xer(const ppc_t *s) { return s->so << 31 | s->ov << 30 | s->ca << 29 | s->xer_lo; }
void ppc_set_xer(ppc_t *s, uint32_t v) { s->so = v >> 31; s->ov = v >> 30 & 1; s->ca = v >> 29 & 1; s->xer_lo = v & 0x1fffffff; }

void ppc_reset(ppc_t *s) {
    memset(s, 0, offsetof(ppc_t, budget));
    s->srr0 = s->srr1 = s->evpr = s->tcr = s->tsr = s->exisr = s->exier = s->iocr = s->reserve = s->ext = s->internal = 0;
    s->pc = 0xfffffffc; s->prg_mask = 0x1fffff;
}

// -------------------------------------------------------------------------------------- exceptions
bool ppc_irq_pending(const ppc_t *s) {              // MAME: MSR.EE gates every interrupt
    return (s->msr & MSR_EE) && ((s->exisr & s->exier) || ((s->tcr & TCR_FIE) && (s->tsr & TSR_FIS)) ||
                                 ((s->tcr & TCR_PIE) && (s->tsr & TSR_PIS)));
}
static void enter(ppc_t *s, uint32_t vec, uint32_t ret) {
    s->srr0 = ret; s->srr1 = s->msr;
    s->msr = (s->msr & ~(MSR_WE | MSR_PR | MSR_EE | MSR_PE | 1)) | (s->msr >> 16 & 1);
    s->pc = (s->evpr & 0xffff0000) | vec;
}
void ppc_take_irq(ppc_t *s) {
    uint32_t v = 0x500;
    if (s->tsr & TSR_PIS) v = 0x1000;
    if (s->tsr & TSR_FIS) v = 0x1010;
    if (s->exisr & s->exier) v = 0x500;
    enter(s, v, s->pc);
}
// EXISR: edge lines set it, level lines (IOCR, and all internal ones) mirror into it
enum { INTERNAL = 0x0cf00000 };
static void ext_levels(ppc_t *s, uint32_t rise) {
    uint32_t level = INTERNAL, lines = s->internal;
    for (int i = 0; i < 5; i++) if (s->ext >> i & 1) lines |= 0x10u >> i;
    // IOCR bits 0, 2, 4, 6, 8 (from the top): 1 = edge
    static const int bit[5] = { 31, 29, 27, 25, 23 };
    for (int i = 0; i < 5; i++) if (!(s->iocr >> bit[i] & 1)) level |= 0x10u >> i;
    s->exisr = ((s->exisr | rise) & ~level) | (lines & level);
}
void ppc_set_ext(ppc_t *s, int line, int on) {
    uint32_t was = s->ext >> line & 1;
    s->ext = (s->ext & ~(1u << line)) | (uint32_t)!!on << line;
    ext_levels(s, on && !was ? 0x10u >> line : 0);
}

void ppc_set_internal(ppc_t *s, uint32_t bit, bool on) {
    s->internal = on ? s->internal | bit : s->internal & ~bit;
    ext_levels(s, 0);
}

// DMA channel registers from 0xc0, eight apart: control, count, destination, source; status at 0xe0.
// The game uses the software memory-to-memory mode, which completes at once here as it does in MAME, and a channel
// that feeds the serial port.
static void dma_irqs(ppc_t *s) {
    for (int ch = 0; ch < 4; ch++)
        ppc_set_internal(s, 0x00800000u >> ch, (s->dcr[0xc0 + 8 * ch] & 0x40000000) && (s->dcr[0xe0] & (0x11u << (27 - ch))));
}
bool ppc_dma_transmit(ppc_t *s, int ch, uint8_t *b) {
    uint32_t *g = &s->dcr[0xc0 + 8 * ch];
    if (!(g[0] >> 31) || !(g[1] & 0xffff)) return false;
    *b = (uint8_t)ppc_rd8(s, g[2]++);
    if (!(--g[1] & 0xffff)) { s->dcr[0xe0] |= 0x80000000u >> ch; dma_irqs(s); }
    return true;
}
static void dma_start(ppc_t *s, int ch) {
    uint32_t *g = &s->dcr[0xc0 + 8 * ch], cr = g[0];
    if ((cr >> 21 & 3) != 2) return;
    static const uint8_t widths[4] = { 1, 2, 4, 16 };
    uint32_t w = widths[cr >> 26 & 3], n = g[1] & 0xffff ? g[1] & 0xffff : 0x10000;
    for (; n; n--) {
        if (w == 1) ppc_wr8(s, g[2], ppc_rd8(s, g[3]));
        else if (w == 2) ppc_wr16(s, g[2], ppc_rd16(s, g[3]));
        else for (uint32_t k = 0; k < w; k += 4) ppc_wr32(s, g[2] + k, ppc_rd32(s, g[3] + k));
        if (cr & 0x01000000) g[3] += w;
        if (cr & 0x02000000) g[2] += w;
    }
    g[1] &= 0xffff0000;
    s->dcr[0xe0] |= 0x80000000u >> ch;
}
static void set_dcr(ppc_t *s, uint32_t n, uint32_t v) {
    if (n >= 256) return;
    if (n == 0xe0) { s->dcr[n] &= ~(v & 0xfff80070); dma_irqs(s); return; }
    s->dcr[n] = v;
    if ((n & ~0x18u) == 0xc0) { if (v >> 31) dma_start(s, n >> 3 & 3); dma_irqs(s); }
}

static bool prot_fault(const ppc_t *s, uint32_t a) {
    bool in = (a >= (s->prot[0] & ~0xfffu) && a < (s->prot[1] & ~0xfffu)) ||
              (a >= (s->prot[2] & ~0xfffu) && a < (s->prot[3] & ~0xfffu));
    return s->msr & MSR_PX ? in : !in;
}

// ------------------------------------------------------------------------------------- instructions
static inline uint32_t rotl(uint32_t v, int n) { return n ? v << n | v >> (32 - n) : v; }
static inline uint32_t mask(int b, int e) {
    uint32_t m1 = 0xffffffffu >> b, m2 = ~(0xffffffffu >> e >> 1);
    return b <= e ? m1 & m2 : m1 | m2;
}
static inline void cr_s(ppc_t *s, int f, uint32_t a, uint32_t b) {
    s->crf[f] = (uint8_t)(((int32_t)a < (int32_t)b ? 8 : (int32_t)a > (int32_t)b ? 4 : 2) | s->so);
}
static inline void cr_u(ppc_t *s, int f, uint32_t a, uint32_t b) { s->crf[f] = (uint8_t)((a < b ? 8 : a > b ? 4 : 2) | s->so); }
static inline void rec(ppc_t *s, uint32_t i, uint32_t v) { if (i & 1) cr_s(s, 0, v, 0); }

static uint32_t get_spr(ppc_t *s, uint32_t n) {
    switch (n) {
    case 0x001: return ppc_get_xer(s);
    case 0x008: return s->lr;
    case 0x009: return s->ctr;
    case 0x013: return s->dar;
    case 0x01a: return s->srr0;
    case 0x01b: return s->srr1;
    case 0x110: case 0x111: case 0x112: case 0x113: return s->sprg[n & 3];
    case 0x11f: return 0x00200000;              // MAME: PVR reads its model number
    case 0x3d4: return s->esr;
    case 0x3d5: return s->dear;
    case 0x3d6: return s->evpr;
    case 0x3d8: return s->tsr;
    case 0x3da: return s->tcr;
    case 0x3db: return s->pit;                  // MAME: the value written, not the count
    case 0x3cc: case 0x3dc: return (uint32_t)(s->timebase(s) >> 32) & 0xffffff;
    case 0x3cd: case 0x3dd: return (uint32_t)s->timebase(s);
    case 0x3de: return s->srr2;
    case 0x3df: return s->srr3;
    case 0x3fc: case 0x3fd: case 0x3fe: case 0x3ff: return s->prot[n & 3];
    case 0x3d7: case 0x3f0: case 0x3f2: case 0x3f4: case 0x3f5: case 0x3f6: case 0x3f7: case 0x3fa: case 0x3fb:
        return s->spr[n];
    default: return 0;
    }
}
static void set_spr(ppc_t *s, uint32_t n, uint32_t v) {
    switch (n) {
    case 0x001: ppc_set_xer(s, v); break;
    case 0x008: s->lr = v; break;
    case 0x009: s->ctr = v; break;
    case 0x013: s->dar = v; break;
    case 0x01a: s->srr0 = v; break;
    case 0x01b: s->srr1 = v; break;
    case 0x110: case 0x111: case 0x112: case 0x113: s->sprg[n & 3] = v; break;
    case 0x3d4: s->esr = v; break;
    case 0x3d5: s->dear = v; break;
    case 0x3d6: s->evpr = v; break;
    case 0x3d8: s->tsr &= ~v; break;
    case 0x3da: s->tcr = (v & ~TCR_WRC) | (s->tcr & TCR_WRC); if (s->timer_changed) s->timer_changed(s, false); break;
    case 0x3db: s->pit = v; if (s->timer_changed) s->timer_changed(s, true); break;
    case 0x3de: s->srr2 = v; break;
    case 0x3df: s->srr3 = v; break;
    case 0x3fc: case 0x3fd: case 0x3fe: case 0x3ff: s->prot[n & 3] = v; break;
    default: s->spr[n] = v; break;
    }
}

// after MAME's ppcfe.cpp
static bool sets_cr(uint32_t i)
{
    int op = (int)(i >> 26), x = i >> 1 & 0x3ff;
    if (op == 10 || op == 11 || op == 13 || op == 28 || op == 29) return true;
    if (op == 20 || op == 21 || op == 23) return i & 1;
    if (op == 19) return x != 16 && x != 528 && x != 50 && x != 150;
    return op == 31 && ((i & 1) || x == 0 || x == 32 || x == 144 || x == 512 || x == 150);
}
int ppc_clocks(uint32_t i, uint32_t before)
{
    int op = (int)(i >> 26), d = i >> 21 & 31, x = i >> 1 & 0x3ff;
    switch (op) {
    case 7: return 4;
    case 16: return (d & 16) || (before && sets_cr(before)) ? 1 : 0;
    case 17: return 3;
    case 18: return 0;
    case 19: return x == 50 ? 3 : x == 16 || x == 528 || x == 150 || x == 51 ? 1 : before && sets_cr(before) ? 1 : 0;
    case 46: case 47: return 32 - d;
    case 31: x &= 0x1ff; return x == 11 || x == 75 || x == 235 ? 4 : x == 459 || x == 491 ? 33 : 1;
    }
    return 1;
}

void ppc_step(ppc_t *s) { ppc_exec(s, ppc_fetch(s, s->pc)); }

void ppc_exec(ppc_t *s, uint32_t i) {
    uint32_t *r = s->r, pc = s->pc, next = pc + 4;
    int op = i >> 26, rd = i >> 21 & 31, ra = i >> 16 & 31, rb = i >> 11 & 31, xo = i >> 1 & 0x3ff;
    uint32_t simm = (uint32_t)(int16_t)i, uimm = i & 0xffff, a = r[ra], b = r[rb], d = r[rd], a0 = ra ? a : 0;
    int sh = rb, mb = i >> 6 & 31, me = i >> 1 & 31, crfd = i >> 23 & 7;
    s->pc = next;

    switch (op) {
    case 3: b = simm; goto trap;                                                                      // twi
    case 7: r[rd] = a * simm; return;
    case 8: r[rd] = simm - a; s->ca = simm >= a; return;
    case 10: cr_u(s, crfd, a, uimm); return;
    case 11: cr_s(s, crfd, a, simm); return;
    case 12: r[rd] = a + simm; s->ca = r[rd] < a; return;
    case 13: r[rd] = a + simm; s->ca = r[rd] < a; cr_s(s, 0, r[rd], 0); return;
    case 14: r[rd] = a0 + simm; return;
    case 15: r[rd] = a0 + (uimm << 16); return;
    case 16: {                                                                                        // bc
        bool go = true;
        if (!(rd & 4)) { s->ctr--; go = (s->ctr != 0) != !!(rd & 2); }
        if (!(rd & 16)) go = go && (s->crf[ra >> 2] >> (3 - (ra & 3)) & 1) == (uint32_t)(rd >> 3 & 1);
        if (i & 1) s->lr = next;
        if (go) s->pc = (i & 2 ? 0 : pc) + (uint32_t)(int16_t)(i & 0xfffc);
        return; }
    case 17: enter(s, 0xc00, next); return;
    case 18:
        if (i & 1) s->lr = next;
        s->pc = (i & 2 ? 0 : pc) + (uint32_t)((int32_t)(i << 6) >> 6 & ~3);
        return;
    case 19:
        switch (xo) {
        case 0: s->crf[crfd] = s->crf[i >> 18 & 7]; return;
        case 16: case 528: {
            uint32_t t = xo == 16 ? s->lr : s->ctr;
            bool go = true;
            if (xo == 16 && !(rd & 4)) { s->ctr--; go = (s->ctr != 0) != !!(rd & 2); }
            if (!(rd & 16)) go = go && (s->crf[ra >> 2] >> (3 - (ra & 3)) & 1) == (uint32_t)(rd >> 3 & 1);
            if (i & 1) s->lr = next;
            if (go) s->pc = t & ~3u;
            return; }
        case 33: case 129: case 193: case 225: case 257: case 289: case 417: case 449: {
            unsigned x = s->crf[ra >> 2] >> (3 - (ra & 3)) & 1, y = s->crf[rb >> 2] >> (3 - (rb & 3)) & 1, v;
            switch (xo) {
            case 33: v = !(x | y); break;  case 129: v = x & !y; break;  case 193: v = x ^ y; break;
            case 225: v = !(x & y); break; case 257: v = x & y; break;   case 289: v = !(x ^ y); break;
            case 417: v = x | !y; break;   default: v = x | y; break;
            }
            uint8_t bit = (uint8_t)(8 >> (rd & 3));
            s->crf[rd >> 2] = (uint8_t)((s->crf[rd >> 2] & ~bit) | (v ? bit : 0));
            return; }
        case 50: s->msr = s->srr1; s->pc = s->srr0 & ~3u; return;
        case 51: s->msr = s->srr3; s->pc = s->srr2 & ~3u; return;
        case 150: return;
        default: goto illegal;
        }
    case 20: r[ra] = (rotl(d, sh) & mask(mb, me)) | (a & ~mask(mb, me)); rec(s, i, r[ra]); return;
    case 21: r[ra] = rotl(d, sh) & mask(mb, me); rec(s, i, r[ra]); return;
    case 23: r[ra] = rotl(d, b & 31) & mask(mb, me); rec(s, i, r[ra]); return;
    case 24: r[ra] = d | uimm; return;
    case 25: r[ra] = d | uimm << 16; return;
    case 26: r[ra] = d ^ uimm; return;
    case 27: r[ra] = d ^ uimm << 16; return;
    case 28: r[ra] = d & uimm; cr_s(s, 0, r[ra], 0); return;
    case 29: r[ra] = d & uimm << 16; cr_s(s, 0, r[ra], 0); return;
    case 31: break;

    case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39:
    case 40: case 41: case 42: case 43: case 44: case 45: {
        uint32_t ea = (op & 1 ? a : a0) + simm;
        static const uint8_t kind[14] = { 2, 2, 0, 0, 2 | 8, 2 | 8, 0 | 8, 0 | 8, 1, 1, 1 | 4, 1 | 4, 1 | 8, 1 | 8 };
        int k = kind[op - 32], sz = k & 3;
        if (sz && (ea & ((1u << sz) - 1))) goto misaligned;
        if (k & 8) {
            if ((s->msr & MSR_PE) && prot_fault(s, ea)) { s->dear = ea; enter(s, 0x300, pc); return; }
            if (sz == 2) ppc_wr32(s, ea, d); else if (sz) ppc_wr16(s, ea, d); else ppc_wr8(s, ea, d);
        } else {
            uint32_t v = sz == 2 ? ppc_rd32(s, ea) : sz ? ppc_rd16(s, ea) : ppc_rd8(s, ea);
            r[rd] = k & 4 ? (uint32_t)(int16_t)v : v;
        }
        if (op & 1) r[ra] = ea;
        return;
    misaligned:
        s->dar = ea; s->alignment_faults++; enter(s, 0x600, pc);        // MAME: the OEA's DAR, not DEAR
        return; }
    case 46: case 47: {
        uint32_t ea = a0 + simm;
        if (ea & 3) { s->dar = ea; s->alignment_faults++; enter(s, 0x600, pc); return; }
        for (int n = rd; n < 32; n++, ea += 4) {
            if (op == 47) ppc_wr32(s, ea, r[n]);
            else { uint32_t v = ppc_rd32(s, ea); if (n != ra || n == 31) r[n] = v; }    // MAME: rA is loaded only as r31
        }
        return; }
    default: goto illegal;
    }

    switch (xo) {
    case 0: cr_s(s, crfd, a, b); return;
    case 32: cr_u(s, crfd, a, b); return;
    case 4: trap: {
        if (((rd & 16) && (int32_t)a < (int32_t)b) || ((rd & 8) && (int32_t)a > (int32_t)b) || ((rd & 4) && a == b) ||
            ((rd & 2) && a < b) || ((rd & 1) && a > b)) { s->esr = 0x02000000; enter(s, 0x700, pc); }
        return; }
    case 24: r[ra] = b & 32 ? 0 : d << (b & 31); rec(s, i, r[ra]); return;
    case 536: r[ra] = b & 32 ? 0 : d >> (b & 31); rec(s, i, r[ra]); return;
    case 26: r[ra] = d ? (uint32_t)__builtin_clz(d) : 32; rec(s, i, r[ra]); return;
    case 28: r[ra] = d & b; rec(s, i, r[ra]); return;
    case 60: r[ra] = d & ~b; rec(s, i, r[ra]); return;
    case 124: r[ra] = ~(d | b); rec(s, i, r[ra]); return;
    case 284: r[ra] = ~(d ^ b); rec(s, i, r[ra]); return;
    case 316: r[ra] = d ^ b; rec(s, i, r[ra]); return;
    case 412: r[ra] = d | ~b; rec(s, i, r[ra]); return;
    case 444: r[ra] = d | b; rec(s, i, r[ra]); return;
    case 476: r[ra] = ~(d & b); rec(s, i, r[ra]); return;
    case 922: r[ra] = (uint32_t)(int16_t)d; rec(s, i, r[ra]); return;
    case 954: r[ra] = (uint32_t)(int8_t)d; rec(s, i, r[ra]); return;
    case 792: case 824: {
        int n = xo == 824 ? sh : (int)(b & 63);
        r[ra] = (uint32_t)((int32_t)d >> (n > 31 ? 31 : n));
        s->ca = d >> 31 && (n > 31 || (d & ((1u << n) - 1)));
        rec(s, i, r[ra]); return; }
    case 19: r[rd] = ppc_get_cr(s); return;
    case 83: r[rd] = s->msr; return;
    case 144:
        for (int f = 0; f < 8; f++) if (i >> (19 - f) & 1) s->crf[f] = d >> (28 - 4 * f) & 15;
        return;
    case 146: s->msr = d; return;
    case 131: s->msr = (s->msr & ~MSR_EE) | (d & MSR_EE); return;
    case 163: s->msr = (s->msr & ~MSR_EE) | (i & MSR_EE); return;
    case 512: s->crf[crfd] = (uint8_t)(s->so << 3 | s->ov << 2 | s->ca << 1 | (s->xer_lo >> 28 & 1));
              s->so = s->ov = s->ca = 0; s->xer_lo &= ~0x10000000u; return;
    case 339: r[rd] = get_spr(s, (i >> 6 & 0x3e0) | ra); return;
    case 467: set_spr(s, (i >> 6 & 0x3e0) | ra, d); return;
    case 323: { uint32_t n = (i >> 6 & 0x3e0) | ra;
        r[rd] = n == 0x40 ? s->exisr : n == 0x42 ? s->exier : n == 0xa0 ? s->iocr : n < 256 ? s->dcr[n] : 0; return; }
    case 451: { uint32_t n = (i >> 6 & 0x3e0) | ra;
        if (n == 0x40) { s->exisr &= ~d; ext_levels(s, 0); }
        else if (n == 0x42) s->exier = d;
        else if (n == 0xa0) { s->iocr = d; ext_levels(s, 0); }
        else set_dcr(s, n, d);
        return; }

    case 23: case 55: case 87: case 119: case 279: case 311: case 343: case 375: case 151: case 183: case 215: case 247:
    case 407: case 439: case 534: case 662: case 790: case 918: case 20: case 150: {
        uint32_t ea = a0 + b;
        bool st = xo == 151 || xo == 183 || xo == 215 || xo == 247 || xo == 407 || xo == 439 || xo == 662 || xo == 918 || xo == 150;
        bool up = xo == 55 || xo == 119 || xo == 311 || xo == 375 || xo == 183 || xo == 247 || xo == 439;
        bool rev = xo == 534 || xo == 662 || xo == 790 || xo == 918;
        int sz = xo == 87 || xo == 119 || xo == 215 || xo == 247 ? 0 :
                 xo == 279 || xo == 311 || xo == 343 || xo == 375 || xo == 407 || xo == 439 || xo == 790 || xo == 918 ? 1 : 2;
        if (up) ea = a + b;
        if (sz && (ea & ((1u << sz) - 1))) { s->dar = ea; s->alignment_faults++; enter(s, 0x600, pc); return; }
        if (st) {
            if ((s->msr & MSR_PE) && prot_fault(s, ea)) { s->dear = ea; enter(s, 0x300, pc); return; }
            if (xo == 150 && !s->reserve) { s->crf[0] = (uint8_t)s->so; return; }       // MAME: the flag alone, no address
            uint32_t v = !rev ? d : sz == 1 ? __builtin_bswap16((uint16_t)d) : __builtin_bswap32(d);
            if (sz == 2) ppc_wr32(s, ea, v); else if (sz) ppc_wr16(s, ea, v); else ppc_wr8(s, ea, v);
            if (xo == 150) { s->reserve = 0; s->crf[0] = (uint8_t)(2 | s->so); }
        } else {
            uint32_t v = sz == 2 ? ppc_rd32(s, ea) : sz ? ppc_rd16(s, ea) : ppc_rd8(s, ea);
            if (rev) v = sz == 1 ? __builtin_bswap16((uint16_t)v) : __builtin_bswap32(v);
            if (xo == 343 || xo == 375) v = (uint32_t)(int16_t)v;
            if (xo == 20) s->reserve = 1;
            r[rd] = v;
        }
        if (up) r[ra] = ea;
        return; }
    case 597: case 533: case 725: case 661: {
        uint32_t n = xo == 597 || xo == 725 ? (uint32_t)(rb ? rb : 32) : s->xer_lo & 0x7f;
        uint32_t ea = xo == 597 || xo == 725 ? a0 : a0 + b;
        for (uint32_t k = 0; k < n; k++, ea++) {
            uint32_t *g = &r[(rd + k / 4) & 31]; int bs = 24 - 8 * (k & 3);
            if (xo == 725 || xo == 661) ppc_wr8(s, ea, *g >> bs);
            else { uint32_t v = ppc_rd8(s, ea); *g = k & 3 ? *g | v << bs : v << 24; }  // MAME: the first byte clears it
        }
        return; }
    case 1014: { uint32_t ea = (a0 + b) & ~31u; for (int k = 0; k < 8; k++) ppc_wr32(s, ea + 4 * k, 0); return; }  // MAME: 32
    case 982: case 454: case 966: case 262: s->icache_flush = 1; return;
    case 86: case 470: case 54: case 278: case 246: case 598: case 854: return;
    case 486: case 998: r[rd] = 0; return;                                                            // MAME
    }

    bool oe = i & 0x400, ov = false; uint32_t v, ci = s->ca, x, y; uint64_t t;
    switch (xo & 0x1ff) {
    case 8:   x = ~a; y = b;   ci = 1; goto addc;
    case 10:  x = a;  y = b;   ci = 0; goto addc;
    case 136: x = ~a; y = b;   goto addc;
    case 138: x = a;  y = b;   goto addc;
    case 200: x = ~a; y = 0;   goto addc;
    case 202: x = a;  y = 0;   goto addc;
    case 232: x = ~a; y = ~0u; goto addc;
    case 234: x = a;  y = ~0u;
    addc:     t = (uint64_t)x + y + ci; v = (uint32_t)t; s->ca = (uint32_t)(t >> 32); goto addov;
    case 40:  x = ~a; y = b; v = b - a; goto addov;
    case 266: x = a;  y = b; v = a + b;
    addov:    ov = ~(x ^ y) & (x ^ v) & 0x80000000u; break;
    case 104: v = 0u - a; ov = a == 0x80000000u; break;
    case 11:  v = (uint32_t)((uint64_t)a * b >> 32); oe = false; break;
    case 75:  v = (uint32_t)((int64_t)(int32_t)a * (int32_t)b >> 32); oe = false; break;
    case 235: { int64_t p = (int64_t)(int32_t)a * (int32_t)b; v = (uint32_t)p; ov = p != (int32_t)p; break; }
    case 459: if (b) v = a / b; else { v = 0; ov = true; } break;                       // MAME: undefined cases give 0
    case 491: if (b && !(a == 0x80000000u && b == ~0u)) v = (uint32_t)((int32_t)a / (int32_t)b); else { v = 0; ov = true; } break;
    default: goto illegal;
    }
    r[rd] = v;
    if (oe) { s->ov = ov; s->so |= ov; }
    rec(s, i, v);
    return;

illegal:
    s->esr = 0x08000000; enter(s, 0x700, pc);
}
