// SPDX-License-Identifier: BSD-3-Clause
// The Hornet sound board: 68000, its RAM, the K056800's sound side, the timer and the RF5C400. One, in globals, as
// Musashi is. After MAME's hornet.cpp and k056800.cpp (Ville Linde). Time is ticks of the 68000's 16 MHz.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { BOARD_HZ = 16000000, BOARD_RATE = 44100, BOARD_FRAMES = 8192 };
// prog: the 512 KB as the set stores them; samples: little-endian words, kept by pointer, a power of two bytes. 0: failed
int board_init(const uint8_t *prog, const uint8_t *samples, uint32_t bytes);
void board_sndres(int run);                     // the PPC's system register 1 bit 7: 0 holds the 68000 in reset
void board_host_write(int reg, uint8_t v);      // the K056800's host side
uint8_t board_host_read(int reg);
int64_t board_time(void);
void board_run(int64_t t);                      // at most 100 ms between two board_take
// The samples since the last call, left and right: a pointer to *n frames, good until the next board_run.
// all: up to now. Otherwise up to where MAME's sound stream would be, for comparing
const int32_t *board_take(int *n, int all);
#ifdef __cplusplus
}
#endif
