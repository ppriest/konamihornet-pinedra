// SPDX-License-Identifier: LGPL-3.0-only
// The TV's game mode: the HDMI Forum's vendor packet with "auto low latency mode", which the HDMI transmitter (ADV7513)
// repeats to the TV. From the Pinedra SDK's driver/src/tv.c (github.com/catallo/pinedra-gpu), without its FreeSync, HDR and
// screen modes. New here: nothing is asked while the packet's slot is in use.
//
// The transmitter is on the HPS's I2C bus 1: its main map at 0x39, its packet memory where register 0x45 says, the TV's EDID
// at 0x3F. MiSTer's main program writes 0 to register 0x40, which packets are sent, when it sets a core's video up.
// Every access is one SMBus transaction, so none of main's comes between a register's address and its value.
#include "tv.h"
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

bool tv_game_wanted(void)
{
    const char *e = getenv("PND_TV_GAME"); if (e) return atoi(e) != 0;
    bool want = true; char line[96]; FILE *f = fopen("/media/fat/pinedra/settings/all.cfg", "r");
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "tv_game=", 8)) want = atoi(line + 8) != 0;
    if (f) fclose(f);
    return want;
}

#if defined(__linux__) && defined(__arm__)
enum { SLAVE_FORCE = 0x0706, SMBUS = 0x0720, BYTE_DATA = 2, BLOCK_DATA = 8 };       // linux/i2c-dev.h, linux/i2c.h
enum { MAIN = 0x39, EDID = 0x3f, SENT = 0x40, SLOT = 0xe0, SLOT_SENT = 2 };         // spare packet 2 and its bit; main has HDR there
union smbus_data { uint8_t byte; uint16_t word; uint8_t block[34]; };
struct smbus { uint8_t read; uint8_t command; uint32_t size; union smbus_data *data; };
static bool asked;

static int bus_open(int address)
{
    int f = open("/dev/i2c-1", O_RDWR | O_CLOEXEC); if (f < 0) return -1;
    if (ioctl(f, SLAVE_FORCE, address) < 0) { close(f); return -1; }        // main has these addresses open as well
    return f;
}
static int rd(int f, int reg)
{
    union smbus_data d = { 0 }; struct smbus a = { 1, (uint8_t)reg, BYTE_DATA, &d }; return ioctl(f, SMBUS, &a) < 0 ? -1 : d.byte;
}
static bool rd_block(int f, int reg, uint8_t *out, int n)       // 32 at most
{
    union smbus_data d = { 0 }; struct smbus a = { 1, (uint8_t)reg, BLOCK_DATA, &d }; d.block[0] = (uint8_t)n;
    if (ioctl(f, SMBUS, &a) < 0 || d.block[0] != n) return false;
    memcpy(out, d.block + 1, (size_t)n); return true;
}
static bool wr(int f, int reg, int v)
{
    union smbus_data d = { .byte = (uint8_t)v }; struct smbus a = { 0, (uint8_t)reg, BYTE_DATA, &d }; return ioctl(f, SMBUS, &a) >= 0;
}
static int main_open(void)
{
    int m = bus_open(MAIN); if (m >= 0 && (rd(m, 0xf5) != 0x75 || rd(m, 0xf6) != 0x11)) { close(m); m = -1; }
    return m;
}
// what the TV says of itself, as the transmitter read it
static bool edid_read(int m, uint8_t b[256])
{
    int state = rd(m, 0x42); if (state < 0 || (state & 0x60) != 0x60) return false;     // no TV, or one that is off
    int e = bus_open(EDID); if (e < 0) return false;
    bool ok = true;
    for (int at = 0; at < 256 && ok; at += 32) {
        if (rd_block(e, at, b + at, 32)) continue;
        for (int i = at; i < at + 32 && ok; i++) { int v = rd(e, i); ok = v >= 0; b[i] = (uint8_t)v; }
    }
    close(e); static const uint8_t HEAD[8] = { 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0 };
    return ok && !memcmp(b, HEAD, 8) && b[126] && b[128] == 2;
}
// the HDMI Forum's block in the first extension: a source sends its packets to no TV without it
static bool has_game_mode(const uint8_t *b)
{
    for (int i = 132, end = 128 + b[130]; i < end && i < 255;) {
        int n = b[i] & 31; if (i + n >= 256) break;
        if (b[i] >> 5 == 3 && n >= 8 && b[i + 1] == 0xd8 && b[i + 2] == 0x5d && b[i + 3] == 0xc4) return b[i + 8] & 2;
        i += n + 1;
    }
    return false;
}
static int packets_open(int m) { int at = rd(m, 0x45); return at < 0 ? -1 : bus_open(at >> 1); }
static bool packet(int p, const uint8_t *d, int n)
{
    bool ok = wr(p, SLOT + 0x1f, 0x80);         // the old one stays on the wire meanwhile
    for (int i = 0; i < 31; i++) ok &= wr(p, SLOT + i, i < n ? d[i] : 0);
    return wr(p, SLOT + 0x1f, 0) && ok;
}

bool tv_game(void)
{
    static const uint8_t GAME[9] = { 0x81, 0x01, 0x05, 0x7d, 0xd8, 0x5d, 0xc4, 0x01, 0x02 };       // the fourth makes their sum 0
    uint8_t b[256]; int m = main_open(); if (m < 0) return false;
    int sent = rd(m, SENT), p = -1; bool ok = false;
    if (sent >= 0 && !(sent & SLOT_SENT) && edid_read(m, b) && has_game_mode(b) && (p = packets_open(m)) >= 0) {
        ok = asked = packet(p, GAME, sizeof GAME) && (sent = rd(m, SENT)) >= 0 && wr(m, SENT, sent | SLOT_SENT);
        close(p);
    }
    close(m); return ok;
}
void tv_restore(void)
{
    if (!asked) return;
    asked = false; int m = main_open(); if (m < 0) return;
    int sent = rd(m, SENT), p = packets_open(m);
    if (sent >= 0) wr(m, SENT, sent & ~SLOT_SENT);
    if (p >= 0) { packet(p, 0, 0); close(p); }
    close(m);
}
#else
bool tv_game(void) { return false; }
void tv_restore(void) { }
#endif
