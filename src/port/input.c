// SPDX-License-Identifier: GPL-3.0-or-later
#include "input.h"
#include "../host/link.h"
#include "../machine/machine.h"

// a player's inputs as the ring has a pad: right, left, down, up, then the names of the core's J line
enum { RIGHT = 1, LEFT = 2, DOWN = 4, UP = 8, POWER = 0x10, SHOT = 0x20, MISSILE = 0x40, PAUSE = 0x80, TEST = 0x100, SERVICE = 0x200, COIN = 0x400, START = 0x800, SERVICE_POLLS = 10 };
static uint32_t next, pads[2], stick, keys[2], quit, service, shoulders; static int stick_x, stick_y, wheel, gun[4]; static int service_left; static bool paused, pause_held, overlay, overlay_held;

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
        if ((v & 0x1ff) == 0x01) { bool down = v & 0x200; if (down && !overlay_held) overlay = !overlay; overlay_held = down; }     // F9; a held key repeats
        for (unsigned k = 0; k < sizeof KEYS / sizeof *KEYS; k++) if (KEYS[k].code == (v & 0x1ff)) {
            uint32_t *p = &keys[KEYS[k].player]; *p = v & 0x200 ? *p | KEYS[k].what : *p & ~(uint32_t)KEYS[k].what;
        }
    } else if (type == 3 || type == 5) {
        pads[type == 5] = v & 0xfff & ~(uint32_t)(TEST | SERVICE);      // the OSD's and the keyboard's alone
        if (type == 3) shoulders = v & (TEST | SERVICE);                // L and R
    }
    else if (type == 4) { int x = stick_x = (int8_t)v, y = stick_y = (int8_t)(v >> 8); stick = (x > 48 ? RIGHT : x < -48 ? LEFT : 0) | (y > 48 ? DOWN : y < -48 ? UP : 0); }
}

// The core counts its events from 0 after a load, but writes the count only with an event: until then an earlier core's is there. So the
// ring is emptied here, and what is in it at the first new count is ours.
enum { NONE = 0xffffffffu }; static bool begun;
static bool written(uint32_t i) { uint32_t hi = *link_ctrl(0x2804 + 8 * (i & 255)); return hi >> 16 == (i & 0xffff) && hi >> 12 & 15; }
void input_open(void)
{
    for (uint32_t i = 0; i < 256; i++) *link_ctrl(0x2804 + 8 * i) = 0;
    *link_ctrl(0x2000) = NONE; begun = false; quit = *link_ctrl(0x201c) >> 31; service = *link_ctrl(0x201c) >> 30 & 1; service_left = 0; shoulders = 0; pads[0] = pads[1] = keys[0] = keys[1] = stick = 0; stick_x = stick_y = wheel = 0; gun[0] = gun[2] = 280; gun[1] = gun[3] = 220; paused = pause_held = false;
}
static uint8_t player(uint32_t b)       // IN0 and IN1
{
    return (uint8_t)~((b & START ? 0x80 : 0) | (b & UP ? 0x40 : 0) | (b & DOWN ? 0x20 : 0) | (b & LEFT ? 0x10 : 0) | (b & RIGHT ? 8 : 0) | (b & POWER ? 4 : 0) | (b & SHOT ? 2 : 0) | (b & MISSILE ? 1 : 0));
}
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
// The wheel is the stick, or turns while left or right is held and comes back. Power Up is the gas, Shot the brake, up and down or R and L the gears
static uint32_t drive(uint32_t b, uint16_t analog[4])
{
    enum { MIDDLE = 0x3ff, TURN = 48, BACK = 96 }; int to = b & RIGHT ? MIDDLE : b & LEFT ? -MIDDLE : 0, step = to ? TURN : BACK;
    wheel += clamp(to - wheel, -step, step); int x = stick_x > 8 || stick_x < -8 ? clamp(stick_x * 8, -MIDDLE, MIDDLE) : wheel;
    analog[0] = (uint16_t)(MIDDLE + x); analog[1] = b & POWER ? 0x7ff : 0; analog[2] = b & SHOT ? 0x7ff : 0; return b & (START | UP | DOWN);
}
// The guns' cursors move with the pads, and the first one's with the stick. Trigger and bomb are Power Up and Shot
static uint32_t aim(int k, uint32_t b, int x, int y, uint16_t analog[4])
{
    enum { STEP = 8 }; int *g = &gun[2 * k];
    g[0] = clamp(g[0] + (b & RIGHT ? STEP : b & LEFT ? -STEP : x / 10), 0, 560); g[1] = clamp(g[1] + (b & DOWN ? STEP : b & UP ? -STEP : y / 10), 0, 440);
    analog[2 * k] = (uint16_t)g[0]; analog[2 * k + 1] = (uint16_t)g[1]; return b & ~(uint32_t)(RIGHT | LEFT | DOWN | UP);
}
void input_poll(uint8_t in[3], uint16_t analog[4], unsigned boards)
{
    uint32_t n = *link_ctrl(0x2000);
    if (!begun) { begun = n != NONE; next = n; if (begun) while (n - next < 256 && written(next - 1)) next--; }
    if (n - next > 256) next = n - 256;                     // the oldest are lost
    for (; next != n; next++) {
        if (!written(next)) break;                          // not in memory yet
        volatile uint32_t *e = link_ctrl(0x2800 + 8 * (next & 255)); event(e[1] >> 12 & 15, e[0]);
    }
    uint32_t a = pads[0] | stick | keys[0], b = pads[1] | keys[1]; bool p = (a | b) & PAUSE;
    if (p && !pause_held) paused = !paused;
    pause_held = p;
    if ((*link_ctrl(0x201c) >> 30 & 1) != service) { service ^= 1; service_left = SERVICE_POLLS; }       // the OSD's Service Mode: the test switch, pressed for a moment
    if (boards & BOARD_LAN) { a = drive(pads[0] | keys[0] | (shoulders & SERVICE ? UP : 0) | (shoulders & TEST ? DOWN : 0), analog) | (a & (COIN | SERVICE | TEST)); b &= COIN | SERVICE | TEST; }
    else if (boards & BOARD_GUNS) { a = aim(0, pads[0] | keys[0], stick_x, stick_y, analog); b = aim(1, b, 0, 0, analog); }
    if (service_left) { service_left--; a |= TEST; }
    in[0] = player(a); in[1] = player(b);
    in[2] = (uint8_t)~((a & COIN ? 0x80 : 0) | (b & COIN ? 0x40 : 0) | (a & SERVICE ? 0x20 : 0) | ((a | b) & TEST ? 0x10 : 0) | (b & SERVICE ? 8 : 0));
}
bool input_paused(void) { return paused; }
bool input_overlay(void) { return overlay; }
// a core with bit 1 in 0x8014 has 15 kHz as the OSD's 0
uint8_t input_dips(uint8_t usual) { if (*link_ctrl(0x8014) & 2) usual ^= 1; return (uint8_t)(usual ^ ((*link_ctrl(0x2010) >> 25 | *link_ctrl(0x2014) << 7) & ~4u)); }      // the harness stays JAMMA
bool input_quit(void) { return *link_ctrl(0x201c) >> 31 != quit; }
