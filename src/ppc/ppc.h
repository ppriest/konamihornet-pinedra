// SPDX-License-Identifier: GPL-3.0-or-later
// PowerPC 403GA integer core as MAME models it (src/devices/cpu/powerpc): big-endian, no FPU, no MMU.
#pragma once
#include <stdint.h>
#include <stdbool.h>

#define PPC_RAM_SIZE  0x400000u

typedef struct ppc ppc_t;

struct ppc {
    uint32_t r[32];
    uint32_t pc, lr, ctr;
    uint32_t ca, so, ov, xer_lo;        // XER: carry and overflow bits as 0/1, the string count apart
    uint8_t  crf[8];                    // LT 8, GT 4, EQ 2, SO 1
    uint32_t msr;
    int32_t  budget;                    // instructions or clocks left to run
    uint8_t *ram;
    const uint8_t *prg, *data;          // program ROM (2 or 4 MB, mirrored) and data ROM (8 MB window)
    uint32_t prg_mask;                  // its size less one

    uint32_t srr0, srr1, srr2, srr3, sprg[4];
    uint32_t evpr, esr, dear, dar, tcr, tsr, pit, exisr, exier, iocr;
    uint32_t prot[4];                   // PBL1 PBU1 PBL2 PBU2
    uint32_t spr[1024];                 // those without a side effect
    uint32_t dcr[256];                  // bank registers and DMA
    uint32_t reserve, ext, internal;    // ext: lines IRQ0 (bit 0) to IRQ4; internal: serial port and DMA, as EXISR has them
    uint32_t icache_flush;              // set by icbi and iccci
    uint32_t alignment_faults;

    // devices: a is 31 bits and word aligned, mask names the bytes taking part
    uint32_t (*io_read)(ppc_t *, uint32_t a, uint32_t mask);
    void     (*io_write)(ppc_t *, uint32_t a, uint32_t v, uint32_t mask);
    uint64_t (*timebase)(ppc_t *);
    void     (*timer_changed)(ppc_t *, bool pit);       // PIT written, or TCR
    uint32_t idle_pc;                   // called whenever the program comes to this address by a jump; it may shorten the budget
    void     (*idle)(ppc_t *);
    void     *host;
};

void     ppc_reset(ppc_t *s);
void     ppc_step(ppc_t *s);                        // one instruction, no interrupt check
void     ppc_exec(ppc_t *s, uint32_t insn);         // insn at s->pc
int      ppc_clocks(uint32_t insn, uint32_t before);    // what MAME counts for it. before: the instruction before, 0 after a jump
bool     ppc_irq_pending(const ppc_t *s);           // and enabled
void     ppc_take_irq(ppc_t *s);
void     ppc_set_ext(ppc_t *s, int line, int on);
void     ppc_set_internal(ppc_t *s, uint32_t bit, bool on);
bool     ppc_dma_transmit(ppc_t *s, int ch, uint8_t *b);     // the serial port asks for its next byte
uint32_t ppc_fetch(const ppc_t *s, uint32_t a);

uint32_t ppc_get_cr(const ppc_t *s);
void     ppc_set_cr(ppc_t *s, uint32_t v);
uint32_t ppc_get_xer(const ppc_t *s);
void     ppc_set_xer(ppc_t *s, uint32_t v);

uint32_t ppc_rd8(ppc_t *s, uint32_t a);
uint32_t ppc_rd16(ppc_t *s, uint32_t a);
uint32_t ppc_rd32(ppc_t *s, uint32_t a);
void     ppc_wr8(ppc_t *s, uint32_t a, uint32_t v);
void     ppc_wr16(ppc_t *s, uint32_t a, uint32_t v);
void     ppc_wr32(ppc_t *s, uint32_t a, uint32_t v);
