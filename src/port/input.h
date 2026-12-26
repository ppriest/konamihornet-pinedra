// SPDX-License-Identifier: GPL-3.0-or-later
// Pads and keys from the core's input ring, as the game's three input bytes (active low).
#pragma once
#include <stdbool.h>
#include <stdint.h>

void input_open(void);                  // events from now on
void input_poll(uint8_t in[3]);
bool input_paused(void);                // Pause toggles it
uint8_t input_dips(void);               // the game's DIP byte, from the OSD's options
bool input_quit(void);                  // the OSD's Quit was chosen since input_open
