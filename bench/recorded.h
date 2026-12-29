// SPDX-License-Identifier: GPL-3.0-or-later
// A recorded run (tools/machine_replay.py): the frames with their inputs, the SHARC's answers, and sums over the PPC's
// device writes, one for each receiver, as the order between receivers may differ from MAME's.
#pragma once
#include "../src/ppc/ppc.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static struct { int64_t t; uint32_t in, vblank; } const *rec_frames;     // vblank: the Voodoo gives them already
static struct { uint32_t key, t16, word, data; } const *rec_events;     // word: bit 31 a status, else the shared RAM's 16-bit word, bank in bit 16
static uint32_t rec_nevents, rec_nframes, rec_event, rec_count[7], rec_total[7], rec_step[7]; static const uint64_t *rec_sums[7];
static const uint32_t (*rec_analog)[2]; static uint8_t rec_clock[7]; static int rec_frame; static bool rec_bad;
static bool rec_early;                                      // vblanks from power-on: Thrill Drive and Teraburst take some MAME does not give, so those writes are not compared
static void (*rec_io_write)(ppc_t *, uint32_t, uint32_t, uint32_t);
static const char *const rec_names[7] = { "graphics", "sound", "NVRAM, serial and others", "scroll", "watchdog", "interrupt", "LED" };

static const void *rec_load(const char *dir, const char *name, size_t *len)
{
    char p[512]; snprintf(p, sizeof p, "%s/%s", dir, name); int f = open(p, O_RDONLY); struct stat st;
    if (f < 0 || fstat(f, &st)) { perror(p); exit(2); }
    void *b = mmap(0, (size_t)st.st_size, PROT_READ, MAP_PRIVATE | MAP_POPULATE, f, 0); close(f); if (len) *len = (size_t)st.st_size;
    if (b == MAP_FAILED) { perror(p); exit(2); }
    return b;
}
static const uint8_t *rec_security(const char *dir) { char p[512]; snprintf(p, sizeof p, "%s/security.bin", dir); return access(p, F_OK) ? 0 : rec_load(dir, "security.bin", 0); }
static bool rec_open(const char *dir)
{
    const uint8_t *p = rec_load(dir, "replay.bin", 0); const uint32_t *h = (const uint32_t *)(const void *)p; if (h[0] != 0x34475250) return false;
    rec_nevents = h[1]; rec_nframes = h[2]; memcpy(rec_total, h + 4, 28); memcpy(rec_step, h + 11, 28); memcpy(rec_clock, p + 72, 7);
    rec_frames = (const void *)(p + 80); rec_events = (const void *)(rec_frames + rec_nframes);
    const uint64_t *q = (const uint64_t *)(const void *)(rec_events + rec_nevents); for (int k = 0; k < 7; k++) { rec_sums[k] = q; q += rec_total[k] / rec_step[k]; }
    if (h[3]) rec_analog = (const void *)q;
    return true;
}
static int rec_stream(uint32_t a, uint32_t mask)            // -1: no device
{
    uint32_t top = a >> 24; if (top != 0x74 && top != 0x78 && top != 0x7d && a >> 4 != 0x4000000) return -1;
    if (top == 0x74 && a >= 0x74080000) return 2;           // Teraburst's gun board
    return a == 0x74000010 ? 3 : top == 0x74 || top == 0x78 ? 0 : a >> 16 == 0x7d03 || (a == 0x7d010004 && mask >> 24) ? 1
         : a == 0x7d010004 && mask == 0xff00 ? 4 : a == 0x7d010004 && mask == 0xff ? 5 : a == 0x7d010000 ? 6 : 2;
}
__attribute__((unused)) static void rec_inputs(uint8_t in[3], uint8_t *dsw, uint16_t analog[4], int frame)
{
    uint32_t v = rec_frames[frame].in; in[0] = (uint8_t)(v >> 24); in[1] = (uint8_t)(v >> 16); in[2] = (uint8_t)(v >> 8); *dsw = (uint8_t)v;
    if (rec_analog) for (int k = 0; k < 4; k++) analog[k] = (uint16_t)(rec_analog[frame][k >> 1] >> 16 * (k & 1));
}
static void rec_write(uint32_t a, uint32_t v, uint32_t mask, bool check)
{
    static uint64_t sum[7]; int q = rec_stream(a, mask); if (q < 0) return;
    uint32_t n = ++rec_count[q]; if (!check || rec_bad || (rec_early && q == 5) || n > rec_total[q]) return;
    uint64_t h = (((uint64_t)a << 32 | (v & mask)) ^ mask * 0x9E3779B97F4A7C15ull) * (2ull * n + 1); h ^= h >> 29; sum[q] += h * 0xBF58476D1CE4E5B9ull;
    if (n % rec_step[q] == 0 && sum[q] != rec_sums[q][n / rec_step[q] - 1]) { printf("DIFFERENT: the %s writes %u to %u, frame %d\n", rec_names[q], n - rec_step[q], n, rec_frame); rec_bad = true; }
}
static void rec_report(void)
{
    for (int k = 0; k < 7; k++) printf("%s: %u writes, MAME %u, the same up to %u\n", rec_names[k], rec_count[k], rec_total[k], (rec_count[k] < rec_total[k] ? rec_count[k] : rec_total[k]) / rec_step[k] * rec_step[k]);
}
