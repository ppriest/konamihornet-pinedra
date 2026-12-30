// SPDX-License-Identifier: GPL-3.0-or-later
#include "input.h"
#include "../host/link.h"
#include "../machine/machine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// a player's inputs as the ring has a pad: right, left, down, up, then the names of the core's J line
enum { RIGHT = 1, LEFT = 2, DOWN = 4, UP = 8, POWER = 0x10, SHOT = 0x20, MISSILE = 0x40, PAUSE = 0x80, TEST = 0x100, SERVICE = 0x200, COIN = 0x400, START = 0x800, SERVICE_POLLS = 10 };
static uint32_t next, pads[2], stick, keys[2], quit, service, shoulders; static int stick_x, stick_y, stick2_x, stick2_y, mouse_x, mouse_y, wheel, gun[4], placed[4]; static uint32_t mouse; static int service_left; static bool paused, pause_held, overlay, overlay_held;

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
    else if (type == 6 && !(v >> 16 & 1)) { stick2_x = (int8_t)v; stick2_y = (int8_t)(v >> 8); }
    else if (type == 2) {               // a PS/2 packet: buttons, the signs of x and y, then x and y, up positive
        mouse = (v & 1 ? POWER : 0) | (v & 2 ? SHOT : 0);
        mouse_x += (int)(v >> 8 & 255) - (v & 0x10 ? 256 : 0); mouse_y -= (int)(v >> 16 & 255) - (v & 0x20 ? 256 : 0);
    }
}

// The OSD's lines are the game's osd.txt. PND_OSD_MAP says where each is in the option word: name:first bit:bits:choices, with commas
// between them. Without it the menu is the core's own, which has the DIP switches at bits 25 to 32 and Service Mode at 62
enum { MONITOR, FLIPV, FLIPH, POST, SERVICE_MODE, WEAVE, STICK1, STICK2, MOUSE, BORDER, LINES };
static struct { int bit, bits; } line[LINES]; static bool mapped;
static uint32_t safe;                   // Pinedra Collection's visible area on a CRT, in percent, as 0x8018 has it; 0: the OSD's
static void find_lines(void)
{
    static const char *const NAMES[LINES] = { "monitor", "flipv", "fliph", "post", "service", "weave", "stick1", "stick2", "mouse", "border" };
    const char *map = getenv("PND_OSD_MAP"); mapped = map && *map; memset(line, 0, sizeof line); line[SERVICE_MODE].bit = mapped ? 0 : 62;
    for (const char *p = map; mapped && p; p = strchr(p, ','), p = p ? p + 1 : 0) for (int k = 0; k < LINES; k++) {
        size_t n = strlen(NAMES[k]); int bit, bits;
        if (!strncmp(p, NAMES[k], n) && sscanf(p + n, ":%d:%d", &bit, &bits) == 2 && bit >= 25 && bit + bits <= 63 && bits < 8) { line[k].bit = bit; line[k].bits = bits; }
    }
}
// the number of the choice; 0, the first one, for a line that is not there
static int option(int k) { uint64_t w = *link_ctrl(0x2010) | (uint64_t)*link_ctrl(0x2014) << 32; return (int)(w >> line[k].bit & ((1u << line[k].bits) - 1)); }
static uint32_t service_word(void) { int b = line[SERVICE_MODE].bit; return b ? *link_ctrl(b < 32 ? 0x2018 : 0x201c) >> (b & 31) & 1 : 0; }

// The core counts its events from 0 after a load, but writes the count only with an event: until then an earlier core's is there. So the
// ring is emptied here, and what is in it at the first new count is ours.
enum { NONE = 0xffffffffu }; static bool begun;
static bool written(uint32_t i) { uint32_t hi = *link_ctrl(0x2804 + 8 * (i & 255)); return hi >> 16 == (i & 0xffff) && hi >> 12 & 15; }
void input_open(void)
{
    for (uint32_t i = 0; i < 256; i++) *link_ctrl(0x2804 + 8 * i) = 0;
    const char *area = getenv("PND_SAFE"); int percent = area ? atoi(area) : 0;
    safe = percent >= 50 && percent < 100 ? 0x8000u | (uint32_t)(percent < 80 ? 20 : 100 - percent) << 8 : 0;
    find_lines(); *link_ctrl(0x2000) = NONE; begun = false; quit = *link_ctrl(0x201c) >> 31; service = service_word(); service_left = 0; memset(placed, 0, sizeof placed); shoulders = 0; pads[0] = pads[1] = keys[0] = keys[1] = stick = 0; stick_x = stick_y = stick2_x = stick2_y = mouse_x = mouse_y = wheel = 0; mouse = 0; gun[0] = gun[2] = 280; gun[1] = gun[3] = 220; paused = pause_held = false;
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
// One axis of a sight. The stick's tilt is a place on the screen, without a dead zone: a light gun is a stick to MiSTer. The sight goes there when
// the tilt changes, so a stick at rest leaves it to the d-pad and the mouse. At its end the stick is a d-pad and moves the sight on, as arcade sticks
// give only the ends. The OSD can have it always aim, or always be a d-pad
enum { AUTO, AIM, DPAD };
static int axis(int at, int size, int dir, int v, int mode, int *was)
{
    enum { STEP = 8, REST = 8, END = 96 }; bool moved = v != *was; *was = v; int far = v < 0 ? -v : v;
    if (!dir && far >= (mode == DPAD ? REST : mode == AIM ? 1000 : END)) dir = v < 0 ? -1 : 1;
    if (dir) at += dir * STEP; else if (moved && mode != DPAD) at = size / 2 + v * (size / 2) / 127;
    return clamp(at, 0, size);
}
// Trigger and bomb are Power Up and Shot, or the mouse's left and right button
static uint32_t aim(int k, uint32_t b, int x, int y, uint16_t analog[4])
{
    enum { WIDTH = 560, HEIGHT = 440, SPEED = 2 }; int *g = &gun[2 * k]; int mode = option(STICK1 + k);
    g[0] = axis(g[0], WIDTH, b & RIGHT ? 1 : b & LEFT ? -1 : 0, x, mode, &placed[2 * k]); g[1] = axis(g[1], HEIGHT, b & DOWN ? 1 : b & UP ? -1 : 0, y, mode, &placed[2 * k + 1]);
    if (option(MOUSE) == k) { g[0] = clamp(g[0] + mouse_x * SPEED, 0, WIDTH); g[1] = clamp(g[1] + mouse_y * SPEED, 0, HEIGHT); b |= mouse; }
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
    uint32_t picture = (uint32_t)option(WEAVE) << 1 | (uint32_t)option(BORDER) << 2 | safe; if (*link_ctrl(0x8018) != picture) *link_ctrl(0x8018) = picture;      // a reset clears it
    if (p && !pause_held) paused = !paused;
    pause_held = p;
    if (service_word() != service) { service ^= 1; service_left = SERVICE_POLLS; }       // the OSD's Service Mode: the test switch, pressed for a moment
    if (boards & BOARD_LAN) { a = drive(pads[0] | keys[0] | (shoulders & SERVICE ? UP : 0) | (shoulders & TEST ? DOWN : 0), analog) | (a & (COIN | SERVICE | TEST)); b &= COIN | SERVICE | TEST; }
    else if (boards & BOARD_GUNS) { a = aim(0, pads[0] | keys[0], stick_x, stick_y, analog); b = aim(1, b, stick2_x, stick2_y, analog); }
    mouse_x = mouse_y = 0;
    if (service_left) { service_left--; a |= TEST; }
    in[0] = player(a); in[1] = player(b);
    in[2] = (uint8_t)~((a & COIN ? 0x80 : 0) | (b & COIN ? 0x40 : 0) | (a & SERVICE ? 0x20 : 0) | ((a | b) & TEST ? 0x10 : 0) | (b & SERVICE ? 8 : 0));
}
bool input_paused(void) { return paused; }
bool input_overlay(void) { return overlay; }
// a core with bit 1 in 0x8014 has 15 kHz as the OSD's 0
uint8_t input_dips(uint8_t usual)
{
    if (*link_ctrl(0x8014) & 2) usual ^= 1;
    if (mapped) return (uint8_t)(usual ^ (option(MONITOR) | option(FLIPV) << 5 | option(FLIPH) << 6 | option(POST) << 7));
    return (uint8_t)(usual ^ ((*link_ctrl(0x2010) >> 25 | *link_ctrl(0x2014) << 7) & ~4u));      // the harness stays JAMMA
}
bool input_quit(void) { return *link_ctrl(0x201c) >> 31 != quit; }
