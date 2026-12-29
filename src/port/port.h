// SPDX-License-Identifier: GPL-3.0-or-later
// The game: the machine on the recompiler, the core at the other end of the link, the sound board on its thread.
#pragma once
#include "../machine/machine.h"
#include <stdbool.h>

typedef struct { const uint8_t *prg, *data, *cg, *sound_prg, *samples, *security; uint32_t sample_bytes; } port_roms;       // security: 0 for a game without the chip
// ns of the frame: running, waiting for the SHARC, for the vblank. The game's scenes handed over and the Voodoo's swaps, counted
typedef struct { int64_t cpu, waited, vblank; uint32_t missed, flips; uint16_t swaps; } port_times;

extern machine_t port_machine;
extern const uint32_t *port_inputs; extern int port_input_frames;      // in place of the pads: IN0, IN1, IN2 from the top byte down, a word a frame
extern const uint32_t (*port_analog)[2];           // with them, ANALOG1 to 4
extern int port_frame_clocks;                       // 0: as the monitor type has it
bool port_load(const port_roms *r);                 // after link_open: the CG ROM into the core's SDRAM, the sound board
void port_reset(const uint8_t nvram[MACHINE_NVRAM], void (*run)(ppc_t *, int32_t));     // power-on, in a new session
// From one vblank to the next. false: the core has none any more
bool port_frame(port_times *t);
