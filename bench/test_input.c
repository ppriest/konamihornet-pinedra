// SPDX-License-Identifier: GPL-3.0-or-later
// Teraburst's sights from pads, sticks and the mouse, on a control block in ordinary memory. bench/build_input.sh builds and runs it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/host/link.h"
#include "../src/machine/machine.h"
#include "../src/port/input.h"

static uint32_t ctrl[0x9000 / 4], n; static uint8_t in[3]; static uint16_t at[4]; static int bad;
volatile uint32_t *link_ctrl(uint32_t o) { return &ctrl[o / 4]; }
static void event(unsigned type, uint32_t v) { ctrl[(0x2800 + 8 * (n & 255)) / 4] = v; ctrl[(0x2804 + 8 * (n & 255)) / 4] = n << 16 | type << 12; ctrl[0x2000 / 4] = ++n; }
static void poll(int k) { while (k--) input_poll(in, at, BOARD_GUNS | BOARD_ADC); }
// Teraburst's osd.txt has these places: monitor 25, weave 26, post 27, stick1 29:28, stick2 31:30, mouse 33:32, service 34
static void start(uint64_t options) { memset(ctrl, 0, sizeof ctrl); n = 0; ctrl[0x2010 / 4] = (uint32_t)options; ctrl[0x2014 / 4] = (uint32_t)(options >> 32); input_open(); poll(1); }
static void number(const char *what, unsigned is, unsigned want) { bad += is != want; printf("%-4s %-44s %02x\n", is == want ? "ok" : "BAD", what, is); }
static void want(const char *what, int x1, int y1, int x2, int y2)
{
    bool ok = at[0] == x1 && at[1] == y1 && at[2] == x2 && at[3] == y2; bad += !ok;
    printf("%-4s %-44s %3d %3d  %3d %3d\n", ok ? "ok" : "BAD", what, at[0], at[1], at[2], at[3]);
}
static void buttons(const char *what, int p1, int p2) { bool ok = in[0] == p1 && in[1] == p2; bad += !ok; printf("%-4s %-44s %02x %02x\n", ok ? "ok" : "BAD", what, in[0], in[1]); }
static uint32_t stick(int x, int y) { return (uint32_t)(x & 255) | (uint32_t)(y & 255) << 8; }
static uint32_t mouse(int b, int x, int y) { return (uint32_t)b | (x < 0 ? 0x10 : 0) | (y < 0 ? 0x20 : 0) | (uint32_t)(x & 255) << 8 | (uint32_t)(y & 255) << 16; }
#define BIT(b) (1ull << (b))
#define P1_AIM BIT(28)
#define P1_DPAD BIT(29)
#define P2_AIM BIT(30)
#define MOUSE_P2 BIT(32)
#define MOUSE_OFF BIT(33)

int main(void)
{
    if (!getenv("PND_OSD_MAP")) { puts("no PND_OSD_MAP"); return 2; }
    start(0); want("at the start", 280, 220, 280, 220);
    number("Bob at first", ctrl[0x8018 / 4], 0); ctrl[0x2010 / 4] = 1u << 26; poll(1); number("Weave, chosen while it runs", ctrl[0x8018 / 4], 2);
    ctrl[0x8018 / 4] = 0; poll(1); number("again after a reset", ctrl[0x8018 / 4], 2); ctrl[0x2010 / 4] = 0; poll(1); number("back to Bob", ctrl[0x8018 / 4], 0);
    setenv("PND_SAFE", "92", 1); start(BIT(26)); number("the Collection's visible area, with Weave", ctrl[0x8018 / 4], 0x8802);
    setenv("PND_SAFE", "100", 1); start(0); number("all of it", ctrl[0x8018 / 4], 0); unsetenv("PND_SAFE"); start(0);
    number("the DIPs, all lines at 0", input_dips(0x7f), 0x7f); ctrl[0x8014 / 4] = 7; number("on a core with 15 kHz as 0", input_dips(0x7f), 0x7e);
    ctrl[0x2010 / 4] = 1u << 25; number("24 kHz", input_dips(0x7f), 0x7f); ctrl[0x2010 / 4] = 1u << 27; number("Skip Post", input_dips(0x7f), 0xfe);
    ctrl[0x2010 / 4] = 0; poll(1); number("no test switch", in[2], 0xff); ctrl[0x201c / 4] = 1u << 2; poll(1); number("Service Mode: the test switch", in[2], 0xef);
    poll(10); number("for a moment", in[2], 0xff);
    event(3, 1 | 8); poll(3); want("d-pad right and up, 3 frames", 304, 196, 280, 220);
    event(3, 0); poll(5); want("let go: stays", 304, 196, 280, 220); buttons("no button from the d-pad", 0xff, 0xff);
    event(5, 2 | 4); poll(2); want("player 2's d-pad", 304, 196, 264, 236); event(5, 0);
    start(0); event(4, stick(64, -32)); poll(10); want("stick part way: a place", 421, 165, 280, 220);
    event(3, 1); poll(1); event(3, 0); poll(9); want("held there: the d-pad moves the sight on", 429, 165, 280, 220);
    event(4, stick(3, -2)); poll(10); want("no dead zone", 286, 217, 280, 220); event(4, stick(1, 0)); poll(1); want("the least tilt", 282, 220, 280, 220);
    event(4, stick(64, -32)); poll(1);
    event(4, stick(127, 0)); poll(2); want("at its end: moves on", 437, 220, 280, 220);
    poll(100); want("to the edge", 560, 220, 280, 220);
    event(4, stick(-128, -128)); poll(200); want("the other corner", 0, 0, 280, 220);
    start(0); event(6, stick(-64, 32)); poll(1); want("player 2's stick", 280, 220, 139, 275);
    event(6, stick(90, 90) | 1 << 16); poll(1); want("the right stick does nothing", 280, 220, 139, 275);
    start(P1_AIM); event(4, stick(127, 127)); poll(1); want("Aim: the end is a place", 560, 440, 280, 220);
    event(4, stick(-128, -128)); poll(1); want("Aim: the other end", 0, 0, 280, 220);
    start(P1_DPAD); event(4, stick(20, 0)); poll(2); want("D-pad: any tilt moves", 296, 220, 280, 220);
    start(P2_AIM); event(6, stick(127, 0)); poll(1); want("Aim for player 2", 280, 220, 560, 220);
    start(0); event(2, mouse(1, 10, 20)); event(2, mouse(1, -4, 5)); poll(1); want("mouse: right 6, up 25", 292, 170, 280, 220); buttons("left button: trigger", 0xfb, 0xff);
    poll(5); want("the motion counts once", 292, 170, 280, 220); event(2, mouse(2, -200, -200)); poll(1); want("far left and down", 0, 440, 280, 220); buttons("right button: bomb", 0xfd, 0xff);
    event(2, mouse(0, 0, 0)); poll(1); buttons("released", 0xff, 0xff);
    start(MOUSE_P2); event(2, mouse(1, 10, 0)); poll(1); want("mouse for player 2", 280, 220, 300, 220); buttons("its trigger", 0xff, 0xfb);
    start(MOUSE_OFF); event(2, mouse(3, 10, 10)); poll(1); want("mouse off", 280, 220, 280, 220); buttons("no buttons", 0xff, 0xff);
    start(0); event(2, mouse(1, 50, 0)); input_poll(in, at, 0); buttons("another game: no mouse", 0xff, 0xff);
    setenv("PND_OSD_MAP", "monitor:25:1:2,weave:26:1:2,post:27:1:2,service:28:0:0", 1); start(~0ull << 28); number("nothing else in 0x8018", ctrl[0x8018 / 4], 0);
    number("no Invincibility line", input_invincible(), 0);
    setenv("PND_OSD_MAP", "monitor:25:1:2,post:26:1:2,service:27:0:0,invincible:28:1:2", 1); start(0); number("Invincibility off", input_invincible(), 0);
    ctrl[0x2010 / 4] = 1u << 28; number("and on, while the game runs", input_invincible(), 1); number("not a DIP switch", input_dips(0x7f), 0x7f);
    unsetenv("PND_OSD_MAP"); start(0); ctrl[0x8014 / 4] = 3; ctrl[0x2010 / 4] = 1u << 30; ctrl[0x2014 / 4] = 1; number("the core's own menu: flip, Skip Post", input_dips(0x7b), 0xda);
    ctrl[0x201c / 4] = 1u << 30; poll(1); number("its Service Mode", in[2], 0xef);
    printf(bad ? "%d wrong\n" : "all right\n", bad); return bad != 0;
}
