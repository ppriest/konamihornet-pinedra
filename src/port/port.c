// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "port.h"
#include "input.h"
#include "../host/cg.h"
#include "../host/link.h"
#include "../ppc/dynarec.h"
#include "../sound/board.h"
#include "../sound/sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { CLOCKS_24K = 547847, CLOCKS_15K = 532534, EARLY = 300000, CG_IMAGE = 0x34000000, CG_BYTES = 0x1000000 };
machine_t port_machine; int port_frame_clocks; const uint32_t *port_inputs, (*port_analog)[2]; int port_input_frames; static int input_frame; static uint32_t flips;
static void (*run_cpu)(ppc_t *, int32_t); static uint8_t *ram; static const port_roms *roms;
static int64_t real_start, time_start, last_vblank, period, waited; static uint16_t vblanks;

static int64_t now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000000LL + t.tv_nsec; }
static void until(int64_t t) { struct timespec s = { t / 1000000000, t % 1000000000 }; clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &s, 0); }

// ---- polls ----
// The machine's time runs ahead of the real one between vblanks, but the SHARC and the sound board live in real time. A read
// that finds nothing new therefore waits until the real time is there too: the game counts its polls, and gives up after some.
// In a tight loop of them the two go on together, in steps. Behind the real time the machine runs faster than it: from one poll to
// the next of a loop at least as much real time goes by all the same, or Thrill Drive gives the SHARC up at power-on.
typedef struct { int64_t at, real; uint32_t accesses, value; int same; } poll;
static int64_t real_clocks(int64_t ns) { return time_start + (ns - real_start) * 4 / 125; }
static uint32_t look(poll *p, uint32_t (*value)(void))
{
    enum { STEP = 3200 };                                   // 0.1 ms
    machine_t *m = &port_machine; int64_t t = machine_now(m); uint32_t v = value();
    p->same = v == p->value && m->accesses == p->accesses + 1 && t - p->at < 400 ? p->same + 1 : 0;
    if (v == p->value) {
        int64_t t0 = now(), n = t0, want = p->same >= 3 ? t + STEP : t, end = t - p->at <= 2 * STEP ? p->real + (t - p->at) * 125 / 4 : 0;
        if (real_clocks(n) < want || n < end) {
            sound_time(t / 2);
            while ((real_clocks(n) < want || n < end) && (v = value()) == p->value) { usleep(20); n = now(); }
            waited += n - t0;
        }
        if (p->same >= 3) machine_skip(m, real_clocks(n));
    }
    p->value = v; p->accesses = m->accesses; p->at = machine_now(m); p->real = now(); return v;
}
static uint32_t on_comm(machine_t *m) { static poll p; (void)m; return look(&p, cg_comm); }
static uint32_t answer(void) { return sound_read(0) | (uint32_t)sound_read(1) << 8; }
static uint8_t on_sound_read(machine_t *m, int reg) { static poll p; (void)m; return (uint8_t)(look(&p, answer) >> (reg & 1 ? 8 : 0)); }
static void on_sound_write(machine_t *m, int reg, uint8_t v) { sound_write(machine_now(m) / 2, reg, v); }
static void on_cg_write(machine_t *m, int target, unsigned enables, uint32_t offset, uint32_t v) 
{
    static uint32_t bank; (void)m; cg_write(target, enables, offset, v);
    if (target == LINK_COMM && enables & 8 && (v & 0x1000000) != bank) { bank ^= 0x1000000; flips++; }
}
static uint32_t on_cg_shared(machine_t *m, uint32_t offset) { (void)m; return cg_shared(offset); }

// ---- power-on ----
bool port_load(const port_roms *r)
{
    enum { PIECE = 0x10000 };
    roms = r;
    uint32_t *w = link_store(CG_IMAGE); const uint32_t *b = (const uint32_t *)(const void *)r->cg;       // the ROM's words are big-endian
    for (uint32_t i = 0; i < CG_BYTES / 4; i++) w[i] = __builtin_bswap32(b[i]);
    for (uint32_t i = 0; i < CG_BYTES; i += PIECE) link_copy(LINK_CGROM, i, CG_IMAGE + i, PIECE / 4);
    uint32_t f = link_fence(); link_send();
    if (!link_wait(f, 10000)) { fprintf(stderr, "the CG ROM was not taken\n"); return false; }
    return board_init(r->sound_prg, r->samples, r->sample_bytes);
}
void port_reset(const uint8_t nvram[MACHINE_NVRAM], void (*run)(ppc_t *, int32_t))
{
    static uint8_t keep[MACHINE_NVRAM]; memcpy(keep, nvram, sizeof keep); machine_t *m = &port_machine;
    if (!ram) {
#ifdef __arm__
        ram = dyn_alloc_ram(); dyn_init(); dyn_clocks = true;
#else
        ram = malloc(PPC_RAM_SIZE);
#endif
    }
#ifdef __arm__
    dyn_reset();
#endif
    run_cpu = run; int64_t t = m->time; machine_init(m, ram, roms->prg, roms->data, keep); if (roms->security) machine_security(m, roms->security);
    // the sound board's time goes on
    m->time += t; m->second_at += t;
    m->cg_write = on_cg_write; m->cg_comm = on_comm; m->cg_shared = on_cg_shared; m->sound_write = on_sound_write; m->sound_read = on_sound_read;
    time_t s = time(0); struct tm c; localtime_r(&s, &c);
    #define BCD(x) (uint8_t)((x) / 10 % 10 << 4 | (x) % 10)
    machine_set_clock(m, (uint8_t[7]){ BCD(c.tm_sec), BCD(c.tm_min), BCD(c.tm_hour), (uint8_t)(c.tm_wday + 1), BCD(c.tm_mday), BCD(c.tm_mon + 1), BCD(c.tm_year) });
    sound_write(m->time / 2, 8, 0); sound_time(m->time / 2);
    cg_open(); input_open(); input_frame = 0; vblanks = link_vblanks(); last_vblank = now(); period = 0;
}

// ---- a frame ----
static bool next_vblank(port_times *t)
{
    int64_t a = now(); uint16_t v;
    if (period && link_vblanks() == vblanks && last_vblank + period - EARLY > a) until(last_vblank + period - EARLY);
    for (int64_t w = 0; (v = link_vblanks()) == vblanks;) { if (!link_waiting(&w, 1000)) return false; if (!period) usleep(50); }
    int64_t n = now(), d = n - last_vblank; t->vblank = n - a; t->missed = (uint16_t)(v - vblanks - 1);
    // seen late: counted from where it should have been
    if (d > 15000000 && d < 19000000 && (!period || (d > period - 200000 && d < period + 200000))) period = period ? period + (d - period) / 16 : d;
    last_vblank = t->missed || !period || d > period + 200000 || d < period - 200000 ? n : last_vblank + period + (d - period) / 4;
    vblanks = v; real_start = n; return true;
}
// Gradius IV: the branch behind the ship's hit test skips the hit (MAME's cheat). It is code, so it is written only when the option changes
// or the game has loaded it again
static void invincible(uint8_t *ram)
{
    static const uint8_t HIT[4] = { 0x40, 0x82, 0x00, 0x14 }, MISS[4] = { 0x40, 0x82, 0x00, 0x18 }; static bool on;
    uint8_t *code = ram + 0x217088; bool want = input_invincible();
    if (want && !memcmp(code, HIT, 4)) { memcpy(code, MISS, 4); on = true; }
    if (!want && on) { if (!memcmp(code, MISS, 4)) memcpy(code, HIT, 4); on = false; }
}
// Thrill Drive and Teraburst do not look at the monitor switch
bool port_frame(port_times *t)
{
    machine_t *m = &port_machine; if (!next_vblank(t)) return false;
    input_poll(m->in, m->analog, m->boards);
    if (input_frame < port_input_frames) { if (port_analog) for (int k = 0; k < 4; k++) m->analog[k] = (uint16_t)(port_analog[input_frame][k >> 1] >> 16 * (k & 1)); uint32_t v = port_inputs[input_frame++]; m->in[0] = (uint8_t)(v >> 24); m->in[1] = (uint8_t)(v >> 16); m->in[2] = (uint8_t)(v >> 8); }
    m->dsw = input_dips(m->dips); if (input_paused()) { t->cpu = t->waited = 0; return true; }
    invincible(m->cpu.ram);
    int64_t a = now(); waited = 0; time_start = m->time;
    machine_vblank(m);
    machine_run(m, m->time + (port_frame_clocks ? port_frame_clocks : m->dsw & 1 || m->boards & (BOARD_LAN | BOARD_GUNS) ? CLOCKS_24K : CLOCKS_15K), run_cpu);
    cg_frame(); sound_time(m->time / 2);
    t->flips = flips; t->swaps = (uint16_t)*link_ctrl(0x8008); t->waited = waited; t->cpu = now() - a - waited; return true;
}
