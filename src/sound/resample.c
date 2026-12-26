// SPDX-License-Identifier: GPL-3.0-or-later
#include "resample.h"
#include <math.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
enum { UP = 160, DOWN = 147 };
static int16_t fir[UP][RS_TAPS] __attribute__((aligned(16)));

static double bessel(double x) { double s = 1, t = 1; for (int k = 1; k < 40; k++) { t *= x / (2 * k) * (x / (2 * k)); s += t; } return s; }
void rs_init(resampler *r)
{
    const double pi = 3.14159265358979, beta = 7.5, cut = 0.93;         // of half the input rate
    memset(r, 0, sizeof *r); r->have = RS_TAPS / 2 - 1;
    for (int p = 0; p < UP; p++) {
        double h[RS_TAPS], sum = 0; int s = 0, i;
        for (i = 0; i < RS_TAPS; i++) {
            double x = i - (RS_TAPS / 2 - 1) - (double)p / UP, w = 2 * x / RS_TAPS;
            h[i] = (x == 0 ? cut : sin(pi * x * cut) / (pi * x)) * (w * w >= 1 ? 0 : bessel(beta * sqrt(1 - w * w)) / bessel(beta)); sum += h[i];
        }
        for (i = 0; i < RS_TAPS; i++) s += fir[p][i] = (int16_t)lrint(h[i] / sum * 32767);
        fir[p][RS_TAPS / 2 - 1 + (p > UP / 2)] += 32767 - s;
    }
}
static int clip(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static inline int point(const int16_t *x, const int16_t *h)
{
#ifdef __ARM_NEON
    int32x4_t s = vdupq_n_s32(0);
    for (int i = 0; i < RS_TAPS; i += 8) { int16x8_t a = vld1q_s16(x + i), b = vld1q_s16(h + i); s = vqdmlal_s16(s, vget_low_s16(a), vget_low_s16(b)); s = vqdmlal_s16(s, vget_high_s16(a), vget_high_s16(b)); }
    int64x2_t t = vpaddlq_s32(s); return clip((int)((vgetq_lane_s64(t, 0) + vgetq_lane_s64(t, 1) + 0x8000) >> 16));
#else
    int64_t s = 0; for (int i = 0; i < RS_TAPS; i++) s += 2 * x[i] * h[i]; return clip((int)((s + 0x8000) >> 16));
#endif
}
int rs_run(resampler *r, const int32_t *in, int n, int16_t *out)
{
    int at = 0, k = 0;
    for (int i = 0; i < n; i++) { r->in[0][r->have + i] = clip(in[2 * i]); r->in[1][r->have + i] = clip(in[2 * i + 1]); }
    r->have += n;
    while (at + RS_TAPS <= r->have) {
        out[2 * k] = point(r->in[0] + at, fir[r->phase]); out[2 * k++ + 1] = point(r->in[1] + at, fir[r->phase]);
        r->phase += DOWN; if (r->phase >= UP) { r->phase -= UP; at++; }
    }
    r->have -= at; for (int c = 0; c < 2; c++) memmove(r->in[c], r->in[c] + at, r->have * 2);
    return k;
}
