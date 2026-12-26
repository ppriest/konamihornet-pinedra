// SPDX-License-Identifier: GPL-3.0-or-later
// src/sound/pcm.c against arcsnd's rf5c400 on random registers:  fuzz_pcm <first seed> <seeds>
#include "rf5c400.h"
#include "pcm.h"
#include <cstdlib>
static u32 x; static u32 rnd() { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
static u32 below(u32 n) { return rnd() % n; }
int main(int, char **v) {
    static u16 rom[0x10000]; int first = atoi(v[1]), seeds = atoi(v[2]); long long frames = 0, runs = 0, redone = 0, loud = 0;
    for (int seed = first; seed < first + seeds; seed++) {
        x = seed * 2654435761u + 1; int kind = seed % 4;
        for (u16 &w : rom) w = kind == 0 ? rnd() : kind == 1 ? (rnd() & 0xff) - 128 : kind == 2 ? (rnd() & 1 ? 0x8000 : 0x7fff) : below(4) ? 0 : rnd();
        rf5c400 a((const u8 *)rom, sizeof rom, 16934400); static pcm b; if (!pcm_init(&b, rom, 0x10000)) { puts("no exact pan multiplier"); return 1; }
        auto w = [&](u32 r, u16 d) { a.write(r, d); pcm_write(&b, r, d); }; s64 t = 0;
        for (int k = 0; k < 60; k++) {
            for (int m = below(24); m >= 0; m--) {
                u32 c = below(32), r = 0x400 + c * 32;
                if (below(3) == 0) {        // a whole voice
                    u32 st = below(0x18000), len = below(4) ? below(6000) + 1 : below(20); u32 en = st + len, lp = below(3) ? below(len + 1) : below(0x20000);
                    w(r + 1, st); w(r, st >> 8 & 0xff00); w(r + 3, en); w(r + 4, (en >> 16 & 0xff) | (lp >> 8 & 0xff00)); w(r + 5, lp);
                    w(r + 2, below(4) ? (3 + below(4)) << 13 | below(0x2000) : rnd()); w(r + 6, below(5) ? below(0x4a) | below(0x4a) << 8 : rnd()); w(r + 7, rnd());
                    w(r + 8, (below(3) ? 0 : below(4) << 14) | below(256)); w(r + 9, below(2) ? below(3) << 8 : rnd()); w(r + 12, below(3) ? below(256) << 8 : rnd()); w(r + 14, rnd());
                    w(1, 0x60 | c);
                } else if (below(3)) w(r + below(17), rnd()); else w(1, rnd() & 0x7f);
            }
            int n = below(4) ? below(900) + 1 : below(9) + 1; static int32_t out[2 * (1000 + PCM_PAD)]; memset(out, 0, sizeof out);
            t += n; a.discard(); a.update_to(t); pcm_run(&b, out, n);
            for (int i = 0; i < n; i++) { if (a.m_out[4 * i] != out[2 * i] || a.m_out[4 * i + 1] != out[2 * i + 1]) { printf("seed %d: step %d frame %d of %d: %d %d, should be %d %d\n", seed, k, i, n, out[2 * i], out[2 * i + 1], a.m_out[4 * i], a.m_out[4 * i + 1]); return 1; } loud += out[2 * i] != 0; }
            for (int i = 0; i < 2 * PCM_PAD; i++) if (out[2 * n + i]) { printf("seed %d: past the end\n", seed); return 1; }
            for (int c = 0; c < 32; c++) { w(8, c); if (a.read(9) != pcm_read(&b, 9)) { printf("seed %d: step %d voice %d position\n", seed, k, c); return 1; } }
            frames += n;
        }
        runs += b.runs; redone += b.redone;
    }
    printf("seeds %d-%d: the same, %lld frames (%lld not silent), %lld envelope runs, %lld done again\n", first, first + seeds - 1, frames, loud, runs, redone);
}
