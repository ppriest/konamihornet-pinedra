// SPDX-License-Identifier: GPL-3.0-or-later
// The sound board on a thread of its own, played through /dev/MrAudio. Start it after board_init; until sound_stop
// the board is the thread's. Time is the emulated machine's, in 16 MHz ticks, and may run in bursts.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    unsigned steps, dry, late, lost;            // dry: the queue ran empty; late: writes past their time; lost: the ring was full
    int output, queue_min;                      // output 0: nothing plays, the clock alone paces; microseconds queued before a step, at least
    int64_t cpu, worst, ahead;                  // ns of CPU, and the longest step; ticks the machine was ahead of the board at most
} sound_stats;
int sound_start(int64_t time, int cpu, int priority, int queue_us);     // cpu -1: any. 0: no thread
void sound_write(int64_t time, int reg, uint8_t v);     // from one thread. reg 0-7: the K056800, 8: SNDRES (bit 7)
void sound_time(int64_t time);                  // from the same: every write before this has been made
uint8_t sound_read(int reg);
void sound_get(sound_stats *s);                 // and starts the counts again
void sound_stop(void);
#ifdef __cplusplus
}
#endif
