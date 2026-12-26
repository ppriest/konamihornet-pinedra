// SPDX-License-Identifier: GPL-3.0-or-later
// A window of MAME's PPC execution replayed: its device reads, interrupts and timebase values fed back in order.
#pragma once
#include "../src/ppc/ppc.h"

typedef struct { uint32_t rw, addr, mask, data; } access_t;
typedef struct { uint32_t at, vec; } irq_t;             // taken before instruction number `at`

typedef struct {
    ppc_t cpu, start;
    uint8_t *ram0, *prg, *data;
    access_t *io; uint32_t nio, io_at;
    irq_t *irq; uint32_t nirq, irq_at;
    uint32_t *tb; uint32_t ntb, tb_at;                  // results of the timebase reads
    bool live, fail, ended;                             // live: no io log, devices stubbed; ended: the log ran out
} replay_t;

void     replay_open(replay_t *r, const char *win, const char *roms, uint8_t *ram);  // ram 0: allocated
void     replay_rewind(replay_t *r);
void     replay_save_events(const replay_t *r, const char *win);
bool     replay_load_events(replay_t *r, const char *win, uint32_t *insns);
bool     replay_raise(replay_t *r, uint32_t vec);       // raise vec's source and take the interrupt
bool     is_tb_read(uint32_t insn);
