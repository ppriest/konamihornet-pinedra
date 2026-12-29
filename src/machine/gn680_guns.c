// SPDX-License-Identifier: BSD-3-Clause
// The positions are after MAME's src/mame/konami/hornet.cpp (Ville Linde, windyfairy), the other answers after the board's program, 715a17.
#include "gn680_guns.h"

uint32_t guns_answer(const gn680_guns *g, const uint16_t at[4])
{
    int x1 = at[0] - 281, y1 = at[1] - 220, x2 = at[2] - 280, y2 = at[3] - 220, v, rest;
    uint32_t toggle = g->command & 0x80;                    // the game tells a new answer from the last one by it
    switch (g->command & 15) {                              // gun 2's y comes in three parts
    case 1: v = x1; rest = y2 >> 4 & 0x70; break;
    case 2: v = y1; rest = y2 >> 1 & 0x78; break;
    case 3: v = x2; rest = y2 << 3 & 0x78; break;
    case 4: return (toggle | 1) << 16 | 0x50;               // the program's version
    case 5: return (toggle | (g->count & 0x7f)) << 16;      // commands and errors so far
    default: return (toggle | 0x7c) << 16;
    }
    return (toggle | (uint32_t)rest | (v >> 8 & 7)) << 16 | (v & 0xff);
}
