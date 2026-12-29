// SPDX-License-Identifier: GPL-3.0-or-later
// The ARM's end of the link to the core: control block, command ring and fences in DDR3 (docs/INTERFACE.md).
// One thread, pinned to one CPU, makes every call: a flush empties only its own CPU's write buffers.
#pragma once
#include <stdbool.h>
#include <stdint.h>

enum { LINK_SHRAM, LINK_COMM, LINK_REG, LINK_TILE, LINK_CHAR, LINK_CGROM };     // targets
enum { LINK_BASE = 0x30000000, LINK_SIZE = 0x10000000, LINK_CTRL = 0x31000000, LINK_RING = 0x31800000,
       LINK_DATA = 0x32000000, LINK_BACK = 0x32400000, LINK_PANEL = 0x32500000 };

bool link_open(uint32_t ring_words);        // maps the memory, checks the core, starts a session. ring_words: a power of two
bool link_attach(uint8_t *window, uint32_t ring_words, void (*idle)(void));     // the same on ordinary memory; idle runs the model
void link_close(void);
bool link_session(void);                    // a new epoch: the board is reset
bool link_lost(void);                       // the core ended the session (its OSD's reset, a load) or a wait ran out: every wait ends at once

void *link_store(uint32_t addr);            // where to write data for the core: write-combined, so in order and without reading
void link_copy(int target, uint32_t offset, uint32_t addr, uint32_t words);
void link_write(int target, unsigned enables, uint32_t offset, uint32_t value);
void link_read(uint32_t offset, uint32_t addr, uint32_t words);
uint32_t link_fence(void);                  // returns the value to wait for
void link_flush(void);                      // what this thread stored is in memory: for the picture, on any CPU
void link_send(void);                       // hands over everything so far

bool link_done(uint32_t fence);
bool link_wait(uint32_t fence, int ms);
bool link_waiting(int64_t *t, int ms);      // for a loop that polls: false after ms. *t: 0 at first
volatile uint32_t *link_ctrl(uint32_t offset);
static inline uint16_t link_vblanks(void) { return (uint16_t)*link_ctrl(0x2008); }
uint64_t link_status(void);                 // 0x8000: SHARC status, its writes, the COMM writes taken
