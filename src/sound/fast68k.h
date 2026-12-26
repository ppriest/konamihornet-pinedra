// SPDX-License-Identifier: GPL-3.0-or-later
// The Hornet sound program's busiest functions in C, on Musashi, with the same output (fast68k.c).
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { FAST_SEQUENCER, FAST_QUEUES, FAST_COMMANDS, FAST_TICK, FAST_VOICE, FAST_TRACKS, FAST_PARTS, FAST_NOTE_ON, FAST_NOTE_ON2, FAST_NOTE_OFF, FAST_N };
enum { FAST_TRAP = 0xa060 };                    // unused opcodes, put where the functions start
extern unsigned fast_done[FAST_N], fast_left[FAST_N];   // calls done in C, and left to the program
// ram: 64 KB at 0x100000, program: 512 KB at 0, a 68000 word to a uint16_t
void fast_init(uint16_t *ram, const uint16_t *program);
void fast_place(uint16_t *program, int on);     // on: after the program has summed its ROM
#ifdef __cplusplus
}
#endif
