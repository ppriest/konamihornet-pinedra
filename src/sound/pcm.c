// SPDX-License-Identifier: BSD-3-Clause
// Tables, registers and the arithmetic of a sample: MAME's src/devices/sound/rf5c400.cpp, copyright-holders:Ville Linde
#include "pcm.h"
#include <math.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

enum { NONE, ATTACK, DECAY, RELEASE };
enum { START_H, START_L, FREQ, END_L, END_LOOP_H, LOOP_L, PAN, EFFECT, VOLUME, ATTACK_RATE, DECAY_RATE = 0xc, RELEASE_RATE = 0xe };
enum { RUN = 128, LARGEST = 16320 };            // a sample after its volume: 32768 * 255 >> 9
static int16_t volume[256];
static double pan[256], attack[0x9f], decay[0x9f], release[0x9f];
static int32_t pan31[256];                      // pan * 2^31, off by less than one, truncating as the double does for every sample

static double rate(const double *t, uint16_t r) { r >>= 8; return t[r & 0x80 ? (r & 0x7f) + 0x1f : r]; }
static void rates(double *t, double r, int min, int max, double first)
{
    for (int i = 0; i < 0x9f; i++) t[i] = i < min ? first : i < max ? r * (max - i) / (max - min) : 0.0;
}

int pcm_init(pcm *p, const uint16_t *rom, uint32_t words)
{
    double max = 255.0; const int hz = 44100; int ok = 1;
    memset(p, 0, sizeof *p); p->rom = rom; p->mask = words - 1;
    for (int i = 0; i < 256; i++) { volume[i] = (uint16_t)max; max /= pow(10.0, (4.5 / (256.0 / 16.0)) / 20); }
    for (int i = 0; i < 0x48; i++) pan[i] = sqrt((double)(0x47 - i)) / sqrt((double)0x47);
    rates(attack, 1.0 / (0.1 * hz), 0x02, 0x80, 1.0);
    rates(decay, -5.0 / (2.0 * hz), 0x20, 0x73, -5.0 / (2.0 * hz));
    rates(release, -5.0 / (0.7 * hz), 0x20, 0x54, -5.0 / (0.7 * hz));
    for (int i = 1; i < 0x47; i++) {            // 0 is 1.0 and from 0x47 on silence
        int32_t m = (int32_t)(pan[i] * 2147483648.0); int s = 1;
        for (int t = 0; t < 2; t++, m++) { for (s = 1; s <= LARGEST && (int)((int64_t)s * m >> 31) == (int)(s * pan[i]); s++); if (s > LARGEST) break; }
        pan31[i] = m; ok &= s > LARGEST;
    }
    return ok;
}

static uint32_t start_of(const pcm_voice *v) { return (uint32_t)(v->reg[START_H] & 0xff00) << 8 | v->reg[START_L]; }
uint16_t pcm_read(const pcm *p, unsigned reg)
{
    const pcm_voice *v = &p->voice[p->asked];
    if (reg == 0x00) return p->status;
    if (reg == 0x09) return v->phase == NONE ? 0 : ((uint32_t)(v->pos >> 16) - start_of(v)) >> 6;
    return reg == 0x13 ? p->rom[p->mem & p->mask] : 0;
}
void pcm_write(pcm *p, unsigned reg, uint16_t d)
{
    if (reg >= 0x400) { p->voice[reg >> 5 & 31].reg[reg & 31] = d; return; }
    switch (reg) {
    case 0x00: p->status = d; break;
    case 0x01: {
        pcm_voice *v = &p->voice[d & 31];
        if ((d & 0x60) == 0x60) { v->pos = (uint64_t)start_of(v) << 16; v->phase = ATTACK; v->level = 0; v->step = rate(attack, v->reg[ATTACK_RATE]); }
        else if (d & 0x40) { if (v->phase != NONE) { v->phase = RELEASE; v->step = v->reg[RELEASE_RATE] & 0x80 ? 0 : rate(release, v->reg[RELEASE_RATE]); } }
        else { v->phase = NONE; v->level = v->step = 0; }
        break;
    }
    case 0x08: p->asked = d & 31; break;
    case 0x09: case 0x11: p->mem = (p->mem & ~0xffffu) | d; break;
    case 0x12: p->mem = (p->mem & 0xffff) | (uint32_t)d << 16; break;
    }
}

typedef struct { uint64_t start, end, loop; uint32_t step; int vol, type, left, right; } params;
static inline int decode(int type, uint16_t w) { return type == 0 ? (int16_t)w : type == 0x40 ? (int16_t)(w << 8) : type == 0x80 ? (int16_t)(w & 0xff00) : 0; }
static inline int scale(int s, int vol) { if (s < 0) s ^= 0x7fff; return s * vol >> 9; }

// one sample with everything that can happen at it
static void one(const pcm *p, pcm_voice *v, const params *q, int32_t *out)
{
    int s = scale(decode(q->type, p->rom[(v->pos >> 16) & p->mask]), q->vol);
    v->level += v->step;
    if (v->phase == ATTACK) {
        if (v->level >= 1.0) { uint16_t d = v->reg[DECAY_RATE]; v->phase = DECAY; v->level = 1.0; v->step = (d & 0x80) || d == 0x100 ? 0 : rate(decay, d); }
    } else if (v->level <= 0.0) { v->phase = NONE; v->level = v->step = 0; }
    s = s * v->level; out[0] += (int)(s * pan[q->left]); out[1] += (int)(s * pan[q->right]);
    v->pos += q->step;
    if (v->pos >> 16 > q->end) { v->pos = (v->pos - (q->loop << 16)) & 0xFFFFFF0000ull; if (v->pos < q->start << 16) v->pos = q->start << 16; }
}

#ifdef __ARM_NEON
static inline int16x8_t apply(int16x8_t x, int32x4_t a, int32x4_t b, uint16x8_t *fraction)
{
    // |x| * gain with 16 bits of fraction; the sign goes back on after truncation
    int16x8_t sign = vshrq_n_s16(x, 15); uint16x8_t m = vreinterpretq_u16_s16(vabsq_s16(x));
    uint32x4_t l = vreinterpretq_u32_s32(vqdmulhq_s32(vreinterpretq_s32_u32(vshll_n_u16(vget_low_u16(m), 16)), a));
    uint32x4_t h = vreinterpretq_u32_s32(vqdmulhq_s32(vreinterpretq_s32_u32(vshll_n_u16(vget_high_u16(m), 16)), b));
    uint16x8x2_t z = vuzpq_u16(vreinterpretq_u16_u32(l), vreinterpretq_u16_u32(h));
    if (fraction) *fraction = z.val[0];
    return vsubq_s16(veorq_s16(vreinterpretq_s16_u16(z.val[1]), sign), sign);
}
// the volume, then the envelope: s in place. Not 0 if a product was too near a whole number to be sure of
static int shape(int16_t *s, int n, int type, int vol, double level, double step)
{
    int i; const int16x4_t vv = vdup_n_s16(vol); const int16x8_t low = vdupq_n_s16(0x7fff);
    for (i = 0; i < n; i += 8) {
        int16x8_t x = vld1q_s16(s + i);
        if (type == 0x40) x = vshlq_n_s16(x, 8); else if (type == 0x80) x = vandq_s16(x, vdupq_n_s16((int16_t)0xff00));
        x = veorq_s16(x, vandq_s16(vshrq_n_s16(x, 15), low));
        vst1q_s16(s + i, vcombine_s16(vshrn_n_s32(vmull_s16(vget_low_s16(x), vv), 9), vshrn_n_s32(vmull_s16(vget_high_s16(x), vv), 9)));
    }
    if (level == 1.0 && step == 0) return 0;
    const double one62 = 4611686018427387904.0; const int64_t d = (int64_t)(step * one62), e0 = (int64_t)(level * one62);
    int64x2_t e[4]; const int64x2_t d8 = vdupq_n_s64(d * 8); uint16x8_t near = vdupq_n_u16(0);
    for (i = 0; i < 4; i++) e[i] = vcombine_s64(vcreate_s64(e0 + d * (2 * i + 1)), vcreate_s64(e0 + d * (2 * i + 2)));
    for (i = 0; i < n; i += 8) {
        int16x8_t x = vld1q_s16(s + i); uint16x8_t f;
        int32x4_t a = vcombine_s32(vshrn_n_s64(e[0], 31), vshrn_n_s64(e[1], 31)), b = vcombine_s32(vshrn_n_s64(e[2], 31), vshrn_n_s64(e[3], 31));
        vst1q_s16(s + i, apply(x, a, b, &f));
        near = vorrq_u16(near, vandq_u16(vcltq_u16(vaddq_u16(f, vdupq_n_u16(4)), vdupq_n_u16(8)), vtstq_s16(x, x)));
        e[0] = vaddq_s64(e[0], d8); e[1] = vaddq_s64(e[1], d8); e[2] = vaddq_s64(e[2], d8); e[3] = vaddq_s64(e[3], d8);
    }
    uint16x4_t o = vorr_u16(vget_low_u16(near), vget_high_u16(near)); return vget_lane_u64(vreinterpret_u64_u16(o), 0) != 0;
}
static inline __attribute__((always_inline)) void place(const int16_t *s, int32_t *out, int n, int32_t l, int32_t r, int full_l, int full_r)
{
    const int32x4_t vl = vdupq_n_s32(l), vr = vdupq_n_s32(r);
    for (int i = 0; i < n; i += 8, out += 16) {
        int16x8_t x = vld1q_s16(s + i), a = full_l ? x : apply(x, vl, vl, 0), b = full_r ? x : apply(x, vr, vr, 0);
        int32x4x2_t o = vld2q_s32(out), u = vld2q_s32(out + 8);
        o.val[0] = vaddw_s16(o.val[0], vget_low_s16(a)); o.val[1] = vaddw_s16(o.val[1], vget_low_s16(b));
        u.val[0] = vaddw_s16(u.val[0], vget_high_s16(a)); u.val[1] = vaddw_s16(u.val[1], vget_high_s16(b));
        vst2q_s32(out, o); vst2q_s32(out + 8, u);
    }
}

// n samples, at most RUN, in which nothing happens: no loop, no change of envelope phase
static void run(pcm *p, pcm_voice *v, const params *q, int32_t *out, int n)
{
    int16_t s[RUN + 8]; double level = v->level; const double step = v->step; int i;
    if (step != 0) { double e = level; for (i = 0; i < n; i++) e += step; v->level = e; }
    const uint32_t at = v->pos >> 16; uint32_t f = v->pos & 0xffff; v->pos += (uint64_t)q->step * n;
    if (!q->vol || q->type == 0xc0 || (q->left >= 0x47 && q->right >= 0x47)) return;
    if (at <= p->mask && (v->pos >> 16) <= p->mask) {
        const uint16_t *w = p->rom + at; const uint32_t d = q->step;
        for (i = 0; i + 8 <= n; i += 8) {
            __builtin_prefetch(w + (f >> 16) + 64);
            for (int k = 0; k < 8; k++, f += d) s[i + k] = w[f >> 16];
        }
        for (; i < n; i++, f += d) s[i] = w[f >> 16];
    } else for (i = 0; i < n; i++, f += q->step) s[i] = p->rom[(at + (f >> 16)) & p->mask];
    vst1q_s16(s + n, vdupq_n_s16(0));
    p->runs += level != 1.0 || step != 0;
    if (shape(s, n, q->type, q->vol, level, step)) {
        p->redone++; f = (v->pos - (uint64_t)q->step * n) & 0xffff;
        for (i = 0; i < n; i++, f += q->step) { level += step; s[i] = scale(decode(q->type, p->rom[(at + (f >> 16)) & p->mask]), q->vol) * level; }
    }
    if (!q->left) { if (!q->right) place(s, out, n, 0, 0, 1, 1); else place(s, out, n, 0, pan31[q->right], 1, 0); }
    else if (!q->right) place(s, out, n, pan31[q->left], 0, 0, 1); else place(s, out, n, pan31[q->left], pan31[q->right], 0, 0);
}
// how many samples from here nothing happens in, up to n
static int quiet(const pcm_voice *v, const params *q, int n)
{
    const uint64_t limit = (q->end + 1) << 16;
    if (v->pos >= limit) return 0;
    if (v->phase == ATTACK ? v->level >= 1.0 : v->level <= 0.0) return 0;
    if (v->step != 0) {
        // two samples short: the sum of the steps is rounded at each
        double k = (v->phase == ATTACK ? 1.0 - v->level : v->level) / fabs(v->step) - 2; if (k < n) n = k > 0 ? (int)k : 0;
    }
    if (v->pos + (uint64_t)q->step * n >= limit) n = (uint32_t)((limit - 1 - v->pos) / q->step);
    return n;
}
#endif

void pcm_run(pcm *p, int32_t *out, int n)
{
    for (int c = 0; c < 32; c++) {
        pcm_voice *v = &p->voice[c]; const uint16_t *r = v->reg; int i = 0;
        const params q = {start_of(v), (uint32_t)(r[END_LOOP_H] & 0xff) << 16 | r[END_L], (uint32_t)(r[END_LOOP_H] & 0xff00) << 8 | r[LOOP_L],
            ((r[FREQ] & 0x1fffu) << (r[FREQ] >> 13)) * 4, volume[r[VOLUME] & 0xff], r[VOLUME] >> 8 & 0xc0, r[PAN] & 0xff, r[PAN] >> 8};
        if (q.start == q.end) continue;
        while (i < n && v->phase != NONE) {
#ifdef __ARM_NEON
            int k = quiet(v, &q, n - i < RUN ? n - i : RUN);
            if (k >= 4) { run(p, v, &q, out + 2 * i, k); i += k; continue; }
#endif
            one(p, v, &q, out + 2 * i++);
        }
    }
}
