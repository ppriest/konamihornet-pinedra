// SPDX-License-Identifier: GPL-3.0-or-later
// The performance overlay, in the look of the Pinedra driver's: drawn by the ARM into the core's panel over the
// picture, or with a core that has none into the picture on the screen, just after each swap.
#pragma once
#include "port.h"
#include <stdbool.h>
#include <stdint.h>

bool overlay_start(int cpu, int priority);              // its thread, asleep while the overlay is off. After link_open
void overlay_stop(void);                                // before link_close
void overlay_frame(const port_times *t, bool on);       // from the game's thread, after every frame

enum { OVERLAY_W = 132, OVERLAY_H = 70, OVERLAY_FRAMES = 120 };
typedef struct { float ms[OVERLAY_FRAMES], cpu[OVERLAY_FRAMES]; bool late[OVERLAY_FRAMES]; float fps, frame, cpu_ms, wait_ms; } overlay_figures;    // oldest first
void overlay_paint(uint16_t *p, const overlay_figures *f);      // OVERLAY_W x OVERLAY_H of RGB565, the picture under it already there
