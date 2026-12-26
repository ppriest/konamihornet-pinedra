// SPDX-License-Identifier: GPL-3.0-or-later
#include "input.h"
#include "../host/link.h"

// a player's inputs as the ring has a pad: right, left, down, up, then the names of the core's J line
enum { RIGHT = 1, LEFT = 2, DOWN = 4, UP = 8, POWER = 0x10, SHOT = 0x20, MISSILE = 0x40, PAUSE = 0x80, TEST = 0x100, SERVICE = 0x200, COIN = 0x400, START = 0x800 };
static uint32_t next, pads[2], stick, keys[2], quit; static bool paused, pause_held;

// PS/2 set 2 codes, bit 8: with the E0 prefix. MAME's default keys
static const struct { uint16_t code; uint8_t player; uint16_t what; } KEYS[] = {
    { 0x174, 0, RIGHT }, { 0x16b, 0, LEFT }, { 0x172, 0, DOWN }, { 0x175, 0, UP }, { 0x14, 0, POWER }, { 0x11, 0, SHOT }, { 0x29, 0, MISSILE },
    { 0x16, 0, START }, { 0x2e, 0, COIN }, { 0x46, 0, SERVICE }, { 0x06, 0, TEST }, { 0x4d, 0, PAUSE },
    { 0x34, 1, RIGHT }, { 0x23, 1, LEFT }, { 0x2b, 1, DOWN }, { 0x2d, 1, UP }, { 0x1c, 1, POWER }, { 0x1b, 1, SHOT }, { 0x15, 1, MISSILE },
    { 0x1e, 1, START }, { 0x36, 1, COIN }, { 0x45, 1, SERVICE },
};

static void event(unsigned type, uint32_t v)
{
    if (type == 1) {
        for (unsigned k = 0; k < sizeof KEYS / sizeof *KEYS; k++) if (KEYS[k].code == (v & 0x1ff)) {
            uint32_t *p = &keys[KEYS[k].player]; *p = v & 0x200 ? *p | KEYS[k].what : *p & ~(uint32_t)KEYS[k].what;
        }
    } else if (type == 3 || type == 5) pads[type == 5] = v & 0xfff;
    else if (type == 4) { int x = (int8_t)v, y = (int8_t)(v >> 8); stick = (x > 48 ? RIGHT : x < -48 ? LEFT : 0) | (y > 48 ? DOWN : y < -48 ? UP : 0); }
}

void input_open(void)
{
    next = *link_ctrl(0x2000); quit = *link_ctrl(0x201c) >> 31; pads[0] = pads[1] = keys[0] = keys[1] = stick = 0; paused = pause_held = false;
}
static uint8_t player(uint32_t b)       // IN0 and IN1
{
    return (uint8_t)~((b & START ? 0x80 : 0) | (b & UP ? 0x40 : 0) | (b & DOWN ? 0x20 : 0) | (b & LEFT ? 0x10 : 0) | (b & RIGHT ? 8 : 0) | (b & POWER ? 4 : 0) | (b & SHOT ? 2 : 0) | (b & MISSILE ? 1 : 0));
}
void input_poll(uint8_t in[3])
{
    uint32_t n = *link_ctrl(0x2000);
    if (n - next > 256) next = n - 256;                     // the oldest are lost
    for (; next != n; next++) {
        volatile uint32_t *e = link_ctrl(0x2800 + 8 * (next & 255)); uint32_t hi = e[1], v = e[0];
        if (hi >> 16 != (next & 0xffff)) break;             // not in memory yet
        event(hi >> 12 & 15, v);
    }
    uint32_t a = pads[0] | stick | keys[0], b = pads[1] | keys[1]; bool p = (a | b) & PAUSE;
    if (p && !pause_held) paused = !paused;
    pause_held = p; in[0] = player(a); in[1] = player(b);
    in[2] = (uint8_t)~((a & COIN ? 0x80 : 0) | (b & COIN ? 0x40 : 0) | (a & SERVICE ? 0x20 : 0) | ((a | b) & TEST ? 0x10 : 0) | (b & SERVICE ? 8 : 0));
}
bool input_paused(void) { return paused; }
uint8_t input_dips(void) { return (uint8_t)(0x7b ^ (*link_ctrl(0x2010) >> 25 | *link_ctrl(0x2014) << 7)); }
bool input_quit(void) { return *link_ctrl(0x201c) >> 31 != quit; }
