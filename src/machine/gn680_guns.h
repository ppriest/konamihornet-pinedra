// SPDX-License-Identifier: BSD-3-Clause
// Teraburst's gun board, GN680: a 68000 that finds where each gun's camera points. Only its answers to the game are here.
#pragma once
#include <stdint.h>

typedef struct { uint16_t command, count; } gn680_guns;
static inline void guns_command(gn680_guns *g, uint16_t v) { g->command = v; g->count++; }
// The two words of the answer. at: gun 1's x (0-560) and y (0-440), gun 2's
uint32_t guns_answer(const gn680_guns *g, const uint16_t at[4]);
