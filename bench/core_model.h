// SPDX-License-Identifier: GPL-3.0-or-later
// A model of the core's end of the link, on ordinary memory: executes the ring into these RAMs.
#pragma once
#include <stdint.h>
typedef struct {
    uint32_t shared[2][0x4000], reg[64], tile[0x8000], chars[0x80000], cgrom[0x400000], status;      // status: what the PPC reads
    int bank; uint16_t comms; uint32_t wraps, nops, copied, written;
    void (*comm)(unsigned enables, uint32_t v);                                     // called for every COMM write
} core_model;
extern core_model model;
uint8_t *model_open(void);                  // the memory for link_attach
void model_step(void);                      // a few commands: link_attach's idle
