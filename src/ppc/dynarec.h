// SPDX-License-Identifier: GPL-3.0-or-later
// PPC403GA to ARMv7-A recompiler. The architectural state is exact at every block boundary.
#pragma once
#include "ppc.h"

typedef struct { uint32_t blocks, insns, code_bytes, flushes, page_faults, interpreted, entries; } dyn_stats_t;
extern dyn_stats_t dyn_stats;
extern bool dyn_clocks;                 // the budget is in MAME's clocks, not instructions. Before dyn_run

uint8_t *dyn_alloc_ram(void);           // the RAM has to come from here: its pages are write-protected when translated
void     dyn_init(void);
void     dyn_reset(void);                // forget every translation
void     dyn_run(ppc_t *s, int32_t n);  // n instructions or clocks, taking enabled interrupts
