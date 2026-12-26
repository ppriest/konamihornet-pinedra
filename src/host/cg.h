// SPDX-License-Identifier: GPL-3.0-or-later
// The PPC's writes to the graphics board on their way into the link: collected here, sent as few copies before every
// write whose order matters. From the thread that owns the link.
#pragma once
#include <stdint.h>

void     cg_open(void);                     // after link_open, or a new session
void     cg_write(int target, unsigned enables, uint32_t offset, uint32_t v);   // LINK_SHRAM to LINK_CHAR; enables bit 3 is bits 31:24
uint32_t cg_comm(void);                     // the SHARC's status, not older than the last COMM write
uint32_t cg_shared(uint32_t offset);        // reads a word back
void     cg_frame(void);                    // once a frame: sends the rest, and takes the next data buffer
typedef struct { uint32_t copies, words, writes, reads, waits; } cg_counts;     // waits: for a data buffer
extern cg_counts cg_stats;
