// SPDX-License-Identifier: BSD-3-Clause
// The ADC12138 converter that a game's wheel, pedals and levers are on: a channel's 12 bits and sign, on four wires.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { bool cs, sclk, in, done, plain; int bits; uint32_t command, result; bool out; } adc12138;       // plain: without the sign

// a write to the port that has the four lines
void adc_lines(adc12138 *a, const uint16_t inputs[4], bool cs, bool conv, bool di, bool sclk);
static inline uint8_t adc_out(const adc12138 *a) { return (uint8_t)(a->out | a->done << 2); }
