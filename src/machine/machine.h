// SPDX-License-Identifier: GPL-3.0-or-later
// The PPC side of the Hornet board: memory map, clock and NVRAM, system registers, interrupts and the interval timer
// round the CPU of src/ppc. The graphics board and the sound board are behind callbacks.
#pragma once
#include "../ppc/ppc.h"
#include "adc12138.h"
#include "gn676_lan.h"
#include "gn680_guns.h"
#include "x76f041.h"

enum { MACHINE_HZ = 32000000, MACHINE_NVRAM = 0x2000 };
enum { CG_SHRAM, CG_COMM, CG_REG, CG_TILE, CG_CHAR };       // as the link's targets

enum { BOARD_LAN = 1, BOARD_GUNS = 2, BOARD_ADC = 4 };     // what a game has beside the main boards. The first two: Thrill Drive, Teraburst

typedef struct machine machine_t;
struct machine {
    ppc_t cpu;
    int64_t time;                           // clocks, at the start of the stretch that runs
    int32_t slice;                          // its length; cpu.budget is what is left of it
    int64_t pit_at, second_at, serial_at;   // the next event of each, INT64_MAX: off
    uint8_t in[3], dsw, dips;               // the ports as the game reads them, active low; the game's usual DIPs
    uint8_t nvram[MACHINE_NVRAM], clock[8]; // M48T58: control, seconds, minutes, hours, day, date, month, year
    uint8_t serial[9], serial_out, cg_board;
    x76f041 security; bool has_security;    // NBA Play By Play's region
    unsigned boards; gn676_lan lan; gn680_guns guns; adc12138 adc;
    uint16_t analog[4];                     // 0-0x7ff. Thrill Drive: wheel, gas, brake. Teraburst: gun 1's x and y, gun 2's
    uint32_t cg_reg[64], cg_tile[0x8000];   // what the program wrote to the tilemap chip: NBA Play By Play reads its RAM back
    bool answered;                                          // the SHARC, once
    uint32_t accesses, idle_accesses, idle_r[32]; uint64_t waited;      // the wait loop; clocks passed over

    // graphics board: offsets in bytes, enables bit 3 is the first byte in PPC order
    void     (*cg_write)(machine_t *, int target, unsigned enables, uint32_t offset, uint32_t v);
    uint32_t (*cg_comm)(machine_t *);                   // the SHARC's status at 0x780C0000
    uint32_t (*cg_shared)(machine_t *, uint32_t offset);
    // sound board: registers 0-7 are the K056800's, 8 is SNDRES in bit 7
    void     (*sound_write)(machine_t *, int reg, uint8_t v);
    uint8_t  (*sound_read)(machine_t *, int reg);
    void    *host;
};

// ram: 4 MB (dyn_alloc_ram's for the dynarec). The callbacks are set by the caller before anything runs
void machine_init(machine_t *m, uint8_t *ram, const uint8_t *prg, const uint8_t *data, const uint8_t *nvram);
void machine_security(machine_t *m, const uint8_t image[X76_IMAGE]);     // after machine_init, for a game that has the chip
void machine_set_clock(machine_t *m, const uint8_t bcd[7]);     // seconds, minutes, hours, day of the week, date, month, year
void machine_vblank(machine_t *m);                              // the 3D board's IRQ0
// run: dyn_run, or an interpreter's loop; it uses up cpu.budget
void machine_run(machine_t *m, int64_t until, void (*run)(ppc_t *, int32_t));
void machine_events(machine_t *m);                              // timer and clock up to m->time
void machine_skip(machine_t *m, int64_t to);                    // from a callback, when the program only waits: no later than its next event
static inline int64_t machine_now(const machine_t *m) { return m->time + m->slice - m->cpu.budget; }
