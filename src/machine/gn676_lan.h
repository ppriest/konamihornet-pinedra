// SPDX-License-Identifier: BSD-3-Clause
// Konami's GN676 network board, revision A, with no other cabinet on the line. Thrill Drive loads its FPGA and tests it at power-on.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t ram[0x8000], reg[0x20]; uint32_t rd, wr, loaded;
    bool reset, waiting, receiving, test;       // waiting for its FPGA's program; test: the one that only answers the self-test
} gn676_lan;

void lan_init(gn676_lan *l);
void lan_reset(gn676_lan *l, bool line);
uint8_t lan_read(gn676_lan *l, uint32_t a);     // a: 0x00000-0x0ffff the FPGA's loader, 0x10000-0x1ffff the network's registers
void lan_write(gn676_lan *l, uint32_t a, uint8_t v);
