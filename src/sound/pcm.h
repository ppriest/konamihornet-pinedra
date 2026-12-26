// SPDX-License-Identifier: BSD-3-Clause
// The Hornet sound board's Ricoh RF5C400: 32 voices, left and right. The samples are those of MAME's
// rf5c400.cpp (Ville Linde and the hoot development team), without its two effect outputs, which Hornet does not use.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint16_t reg[32];
    uint64_t pos;                               // in the ROM's words, 16 bits of fraction
    double level, step;                         // the envelope
    uint8_t phase;
} pcm_voice;
typedef struct {
    const uint16_t *rom; uint32_t mask;         // words
    pcm_voice voice[32];
    uint16_t status, asked; uint32_t mem;
    unsigned runs, redone;                      // envelope runs, and those done again in doubles
} pcm;
enum { PCM_PAD = 8 };                           // frames pcm_run may touch past the end (adding 0)
int pcm_init(pcm *p, const uint16_t *rom, uint32_t words);     // words: a power of two. 0: a pan gain has no exact multiplier
uint16_t pcm_read(const pcm *p, unsigned reg);  // the chip's registers by word; run it to the present before
void pcm_write(pcm *p, unsigned reg, uint16_t d);
void pcm_run(pcm *p, int32_t *out, int n);      // adds n frames (left, right) to out
#ifdef __cplusplus
}
#endif
