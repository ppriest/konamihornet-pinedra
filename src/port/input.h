// SPDX-License-Identifier: GPL-3.0-or-later
// Pads and keys from the core's input ring, as the game's three input bytes (active low) and its wheel and pedals or guns.
#pragma once
#include <stdbool.h>
#include <stdint.h>

void input_open(void);                  // events from now on
void input_poll(uint8_t in[3], uint16_t analog[4], unsigned boards);      // boards: BOARD_LAN has a wheel, BOARD_GUNS has guns
bool input_paused(void);                // Pause toggles it
uint8_t input_dips(uint8_t usual);      // the game's DIP byte: its default with the OSD's options
bool input_overlay(void);               // F9 toggles it
bool input_invincible(void);            // the OSD's Invincibility, which only Gradius IV has
bool input_quit(void);                  // the OSD's Quit was chosen since input_open
