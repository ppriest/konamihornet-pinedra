// SPDX-License-Identifier: GPL-3.0-or-later
// 44.1 kHz to 48 kHz, stereo: 160 filters of 32 points
#pragma once
#include <stdint.h>
enum { RS_IN = 2048, RS_TAPS = 32 };
typedef struct { int16_t in[2][RS_IN + RS_TAPS]; int have, phase; } resampler;
void rs_init(resampler *r);
int rs_run(resampler *r, const int32_t *in, int n, int16_t *out);       // n up to RS_IN / 2; gives the frames in out, at most n * 160 / 147 + 2
