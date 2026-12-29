// SPDX-License-Identifier: BSD-3-Clause
// After MAME's src/mame/konami/konami_gn676_lan.cpp (Ville Linde, windyfairy).
#include "gn676_lan.h"
#include <string.h>

enum { REGS = 0x20, STATUS = 0x40, CONTROL = 0x20, SELF_TEST = 0x3760e3ce };
static uint32_t crc32(const uint8_t *p, uint32_t n)
{
    uint32_t c = ~0u; while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xedb88320 & -(c & 1)); }
    return ~c;
}
static void start(gn676_lan *l) { l->waiting = true; l->receiving = l->test = false; l->loaded = l->rd = l->wr = 0; memset(l->reg, 0, sizeof l->reg); }
void lan_init(gn676_lan *l) { memset(l->ram, 0, sizeof l->ram); l->reset = false; start(l); }
void lan_reset(gn676_lan *l, bool line) { if (line != l->reset) { l->reset = line; start(l); } }

uint8_t lan_read(gn676_lan *l, uint32_t a)
{
    if (a < 0x10000) {
        if (a != STATUS) return 0xff;
        uint8_t v = (uint8_t)(l->receiving << 6 | l->waiting << 5); l->receiving = true; return v;      // a first look finds it not ready
    }
    a &= 0xffff;
    if (l->waiting) return a ? 0 : 0x80;
    if (a >= REGS) return 0;
    uint8_t *r = &l->reg[a], v = *r;
    switch (a) {
    case 1: return (uint8_t)(l->rd >> 8);
    case 2: return (uint8_t)l->rd;
    case 3: v = l->ram[l->rd & 0x7fff]; l->rd = (l->rd + 1) & 0x7fff; return l->test ? v : 0xff;
    case 6: case 7: if (!l->test) return 0x55; ++*r; return (v + 3) & 0x7f;     // 0x55: nobody there
    case 9: v += 6; if (l->test) ++*r; return (uint8_t)((v >> 4 & v >> 5 & v >> 6 & 3) << 4 | (v & 15));
    }
    return v;
}
void lan_write(gn676_lan *l, uint32_t a, uint8_t v)
{
    if (a < 0x10000) {
        if (a != CONTROL || !(v & 0x80)) return;
        l->waiting = l->receiving = false; l->test = crc32(l->ram, l->loaded) == SELF_TEST; memset(l->ram, 0, sizeof l->ram); return;
    }
    a &= 0xffff;
    if (l->waiting) { if (!a && l->loaded < sizeof l->ram) l->ram[l->loaded++] = v; return; }
    if (a >= REGS) return;
    l->reg[a] = v;
    if (a == 1) { l->rd = (l->rd & 0xff) | (uint32_t)v << 8; l->wr = (l->wr & 0xff) | (uint32_t)v << 8; }
    else if (a == 2) { l->rd = (l->rd & 0xff00) | v; l->wr = (l->wr & 0xff00) | v; }
    else if (a == 3) { l->ram[l->wr & 0x7fff] = v; l->wr = (l->wr + 1) & 0x7fff; }
}
