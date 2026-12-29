// SPDX-License-Identifier: BSD-3-Clause
// After MAME's src/devices/machine/x76f041.cpp, copyright-holders:smf. Mass program and erase are left out.
#include "x76f041.h"
#include <string.h>

enum { STOP, RESET, COMMAND, ADDRESS, PASSWORD, VERIFY, READ, WRITE, CONFIG_WRITE, READ_CONFIG, WRITE_CONFIG, NEW_PASSWORD, CLEAR_PASSWORD };
enum { WR, RD, CF };                            // the passwords
enum { BCR1, BCR2, CR, RR, RC };                // config[]: the blocks' rights, control, retries allowed and used

void x76_init(x76f041 *x, const uint8_t image[X76_IMAGE])
{
    memset(x, 0, sizeof *x); memcpy(x->reset, image, 4); memcpy(x->pass, image + 4, 24); memcpy(x->config, image + 28, 8); memcpy(x->data, image + 36, 512);
}
static int kind(const x76f041 *x) { return x->command >> 5; }       // 0 write, 1 read, 2 and 3 the same with the configuration password, 4 configuration
static uint8_t *password(x76f041 *x)
{
    int k = kind(x); return x->pass[k == 0 || (k == 4 && x->address == 0) ? WR : k == 1 || (k == 4 && x->address == 0x10) ? RD : CF];
}
static uint8_t *cell(x76f041 *x) { int a = (x->command & 1) << 8 | x->address; return &x->data[(a & 0x180) | ((a + x->byte) & 0x7f)]; }
static int rights(const x76f041 *x) { return x->config[x->command & 1 ? BCR2 : BCR1] >> (x->address & 0x80 ? 4 : 0) & 15; }    // X, Y: password to write, to read; Z, T: neither
static void refuse(x76f041 *x) { x->state = STOP; x->out = true; x->byte = 0; }
static void allowed(x76f041 *x)
{
    static const uint8_t config[8] = { NEW_PASSWORD, NEW_PASSWORD, NEW_PASSWORD, CLEAR_PASSWORD, CLEAR_PASSWORD, WRITE_CONFIG, READ_CONFIG, 0 };
    if (x->config[CR] & 8) x->config[RC] = 0;
    switch (kind(x)) {
    case 0: x->state = WRITE; break;
    case 1: case 3: x->state = READ; break;
    case 2: x->state = CONFIG_WRITE; break;
    case 4: if (x->address < 0x70 && !(x->address & 15)) { x->state = config[x->address >> 4]; if (x->address != 0x30 && x->address != 0x40) x->byte = 0; } break;
    }
}
static void address(x76f041 *x)
{
    int k = kind(x), r; x->address = x->shift; bool used_up = (x->config[CR] & 4) && x->config[RR] == x->config[RC];
    if (used_up && ((x->config[CR] & 0xc0) == 0x80 || k != 4)) { refuse(x); return; }
    r = rights(x);
    if (k != 4 && ((k == 1 && (r & 3) == 3) || (k == 0 && (r & 2)))) { refuse(x); return; }
    if (k == 4 ? x->address == 0x30 || x->address == 0x40 || x->address >= 0x70 : (k == 0 && !(r & 8)) || (k == 1 && !(r & 4))) allowed(x);
    else { x->state = PASSWORD; x->byte = 0; }
}
static void taken(x76f041 *x)                   // the ninth clock of a byte to the chip
{
    x->out = false;
    switch (x->state) {
    case COMMAND: x->command = x->shift; x->state = ADDRESS; break;
    case ADDRESS: address(x); break;
    case PASSWORD:
        x->buffer[x->byte++] = x->shift;
        if (x->byte == 8) { x->state = VERIFY; x->accepted = !memcmp(password(x), x->buffer, 8); if (!x->accepted && (x->config[CR] & 4)) x->config[RC]++; }
        break;
    case VERIFY: if (x->shift == 0xc0) { if (x->accepted) allowed(x); else x->out = true; } break;
    case WRITE:
        x->buffer[x->byte++] = x->shift; if (x->byte < 8) break;
        if ((rights(x) & 3) == 1) for (x->byte = 0; x->byte < 8; x->byte++) if (x->buffer[x->byte] < *cell(x)) { x->out = true; x->byte = 0; break; }
        if (!x->out) for (x->byte = 0; x->byte < 8; x->byte++) *cell(x) = x->buffer[x->byte];
        x->byte = 0; break;
    case CONFIG_WRITE: *cell(x) = x->shift; x->byte++; break;
    case WRITE_CONFIG: x->config[x->byte++ & 7] = x->shift; x->byte &= 7; break;
    case NEW_PASSWORD:                          // given twice
        x->buffer[x->byte++] = x->shift; if (x->byte < 16) break;
        if (!memcmp(x->buffer, x->buffer + 8, 8)) memcpy(password(x), x->buffer, 8); else x->out = true;
        x->byte = 0; break;
    case CLEAR_PASSWORD: memset(x->pass[x->address == 0x30 ? WR : RD], 0, 8); break;
    }
}
static void clock(x76f041 *x, bool v)
{
    bool up = !x->scl && v, down = x->scl && !v;
    if (x->cs || x->state == STOP) return;
    if (x->state == RESET) {
        if (!down) return;
        x->out = x->reset[x->byte] >> x->bit & 1; if (++x->bit == 8) { x->bit = 0; x->byte = (x->byte + 1) & 3; }
    } else if (!up) return;
    else if (x->state == READ || x->state == READ_CONFIG) {
        if (x->bit < 8) {
            if (!x->bit) x->shift = x->state == READ ? *cell(x) : x->config[x->byte & 7];
            x->out = x->shift >> 7; x->shift = (uint8_t)(x->shift << 1); x->bit++;
        } else { x->bit = 0; x->out = false; if (!x->sda) x->byte++; }
    } else if (x->bit < 8) { x->shift = (uint8_t)(x->shift << 1 | x->sda); x->bit++; }
    else { taken(x); x->bit = 0; x->shift = 0; }
}
static void data(x76f041 *x, bool v)            // moves while the clock is high: start and stop
{
    if (!x->cs && x->scl && v != x->sda) {
        if (v) { x->state = STOP; x->out = false; }
        else {
            if (x->state == STOP) x->state = COMMAND; else if (x->state == READ) x->state = ADDRESS;
            x->bit = x->byte = 0; x->shift = 0; x->out = false;
        }
    }
    x->sda = v;
}
void x76_cs(x76f041 *x, bool v) { if (v != x->cs) { x->state = STOP; if (v) x->out = false; } x->cs = v; }
void x76_lines(x76f041 *x, bool rst, bool sda, bool scl)
{
    if (!x->rst && rst && !x->cs) { x->state = RESET; x->bit = x->byte = 0; }
    x->rst = rst; data(x, sda); clock(x, scl); x->scl = scl;
}
