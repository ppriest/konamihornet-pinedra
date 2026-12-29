// SPDX-License-Identifier: BSD-3-Clause
// The X76F041 security EEPROM that holds a game's region: 512 bytes behind three passwords, on two wires.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { X76_IMAGE = 548 };                       // MAME's file: answer to reset, passwords (write, read, configuration), registers, data
typedef struct {
    uint8_t reset[4], pass[3][8], config[8], data[512];
    bool cs, rst, scl, sda, out, accepted;
    int state, bit, byte; uint8_t shift, command, address, buffer[16];
} x76f041;

void x76_init(x76f041 *x, const uint8_t image[X76_IMAGE]);
void x76_cs(x76f041 *x, bool v);                // low: selected
void x76_lines(x76f041 *x, bool rst, bool sda, bool scl);
static inline bool x76_out(const x76f041 *x) { return x->cs || x->out; }
