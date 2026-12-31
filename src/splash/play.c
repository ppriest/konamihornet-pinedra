// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "play.h"
#include "../host/link.h"
#include "../port/input.h"
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define SPLASH_STANDALONE
// the versions in the corner. A core that does not say its clock has 64 MHz. The driver of this core is the port itself
#define SPLASH_CORE_KIND "hornet"
#define SPLASH_CORE_MHZ (*link_ctrl(0x5c) >> 16 ? *link_ctrl(0x5c) >> 16 : 64)
#ifdef PORT_VERSION
#define SPLASH_DRIVER PORT_VERSION
#endif
#include "splash.c"

int pnd_gl_core_version(char *buf, int n) { uint32_t lo = *link_ctrl(0x58), hi = *link_ctrl(0x5c); return snprintf(buf, (size_t)n, "%u.%u.%u", hi & 0xffff, lo >> 16, lo & 0xffff); }

// ---- the picture as tiles ----
// Pens: 32 steps of brightness by 8 from yellow to white. Pen 0 is transparent, and black is under it.
// A line of the core's picture has the time to fetch 32 different tiles while characters are written to the same SDRAM, not 64: an older line shows
// where it is late. So a picture has half the screen's pixels across, and the core draws each twice.
// The map is 128 x 128 tiles, with two pictures of 32 x 48 beside each other at its top. One is shown while the other is written, and the scroll register,
// which the core takes once a frame, changes them. A picture's own characters are at its number times two banks; character 0 is empty.
enum { SCREEN = 2 * GL_WIDTH, COLUMNS = GL_WIDTH / 8, ROWS = GL_HEIGHT / 8, MAP = 0x2000, MAP_WIDTH = 128, BANK = 2048, TILE_WORDS = 32, LEFT = 41, TOP = 27,    // the raster's back porch after a reset
       REG_SCROLL = 0x20, REG_INCY = 0x24, REG_INCX = 0x28, REG_BANK = 0x30, MAP128 = 0x10000, REG_CLUT = 0x34 };
static uint32_t whiteness[256];
static void palette(uint32_t *w)
{
    for (int i = 0; i < 256; i++) {
        float r = (float)(i >> 3) / 31, white = (float)(i & 7) / 7, g = r * (0.945f + 0.055f * white);
        w[i] = (uint32_t)(r * white * 31 + 0.5f) << 11 | (uint32_t)(i >> 3) << 6 | (uint32_t)(g * 63 + 0.5f);
        whiteness[i] = i ? 7u * 65536 * 16 / (unsigned)i : 0;
    }
}
static uint32_t tiles(uint32_t *chars, uint32_t *map, uint32_t first)        // the characters used
{
    static const uint8_t DITHER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } }; uint32_t used = 0;
    for (int ty = 0; ty < ROWS; ty++) for (int tx = 0; tx < COLUMNS; tx++) {
        uint8_t pen[64]; unsigned any = 0;
        for (int y = 0; y < 8; y++) {
            const gl_pixel *p = &gl_pixels[ty * 8 + y][tx * 8];
            for (int x = 0; x < 8; x++) {
                unsigned r = (unsigned)p[x].r >> 6, b = (unsigned)p[x].b >> 6, d = DITHER[y & 3][x & 3], l = (r * 506 + d * 256 + 128) >> 12, w = (b * whiteness[r] + d * 65536 + 32768) >> 20;     // 506: 31.5 * 16 * 256 / 255
                any |= pen[y * 8 + x] = l ? (uint8_t)((l > 31 ? 31 : l) << 3 | (w > 7 ? 7 : w)) : 0;
            }
        }
        map[ty * COLUMNS + tx] = any ? first + used : 0; if (!any) continue;
        uint32_t *c = chars + used++ * TILE_WORDS; for (int i = 0; i < 32; i++) c[i] = (uint32_t)pen[2 * i] << 16 | pen[2 * i + 1];
    }
    return used;
}

// ---- to the core ----
static bool done(void) { uint32_t f = link_fence(); link_send(); return link_wait(f, 500); }
static bool clear(void)
{
    memset(link_store(LINK_DATA), 0, BANK * TILE_WORDS * 4); link_copy(LINK_TILE, 0, LINK_DATA, 2 * MAP);
    for (uint32_t b = 0; b < 4; b++) { link_write(LINK_REG, 15, REG_BANK, MAP128 | b); link_copy(LINK_CHAR, 0, LINK_DATA, BANK * TILE_WORDS); }
    return done();
}
static bool start(void)
{
    uint32_t w[256]; palette(w); if (!clear()) return false;
    memcpy(link_store(LINK_DATA), w, sizeof w); link_copy(LINK_TILE, 0, LINK_DATA, 256); link_write(LINK_REG, 15, REG_CLUT, 0);
    link_write(LINK_REG, 15, REG_INCY, 0x1000); link_write(LINK_REG, 15, REG_INCX, 0x8000000); return done();
}
static bool show_picture(unsigned k)                            // 0 or 1. Returns when the core has it all
{
    uint32_t *chars = link_store(LINK_DATA), map = LINK_DATA + ROWS * COLUMNS * TILE_WORDS * 4, *m = link_store(map), first = k * 2 * BANK + 1, n = tiles(chars, m, first);
    for (uint32_t i = 0; i < n;) {
        uint32_t c = first + i, run = BANK - c % BANK; if (run > n - i) run = n - i;
        link_write(LINK_REG, 15, REG_BANK, MAP128 | c / BANK); link_copy(LINK_CHAR, c % BANK * TILE_WORDS * 4, LINK_DATA + i * TILE_WORDS * 4, run * TILE_WORDS); i += run;
    }
    for (uint32_t y = 0; y < ROWS; y++) link_copy(LINK_TILE, (MAP + y * MAP_WIDTH + k * COLUMNS) * 4, map + y * COLUMNS * 4, COLUMNS);
    link_write(LINK_REG, 15, REG_SCROLL, (uint32_t)((int)k * SCREEN - LEFT) * 8 << 16 | (0x2000 - TOP * 16)); return done();
}
static bool taken(uint16_t since)                               // the scroll register, written before that vblank, is what the core draws with
{
    enum { TAKEN_US = 2500 }; int64_t t = 0; uint16_t n;        // a vblank lasts 44 lines of 40 us, and the core takes it at its end
    while ((n = link_vblanks()) == since) { if (!link_waiting(&t, 500)) return false; usleep(200); }
    if ((uint16_t)(n - since) == 1) usleep(TAKEN_US);
    return !link_lost();
}

// ---- when ----
static bool wanted(void)
{
    const char *e = getenv("PND_SPLASH"); if (e && (*e == '0' || *e == '1')) return *e == '1';
    char line[96], now[48], seen[48] = ""; bool off = false; FILE *f = fopen("/media/fat/pinedra/settings/all.cfg", "r");
    if (f) { while (fgets(line, sizeof line, f)) if (!strncmp(line, "splash=", 7)) off = !atoi(line + 7); fclose(f); }
    struct stat st; if (off || stat("/tmp/CORENAME", &st)) return false;        // written at every core load
    snprintf(now, sizeof now, "%lld.%09ld", (long long)st.st_mtim.tv_sec, (long)st.st_mtim.tv_nsec);
    if ((f = fopen("/tmp/pinedra_splash", "r"))) { if (!fgets(seen, sizeof seen, f)) *seen = 0; fclose(f); }        // the driver's mark too
    if (!strcmp(now, seen)) return false;
    if ((f = fopen("/tmp/pinedra_splash", "w"))) { fputs(now, f); fclose(f); }
    return true;
}
static bool pressed(void)                                       // since input_open, which emptied the ring
{
    if (*link_ctrl(0x2000) == 0xffffffff) return false;
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t type = *link_ctrl(0x2804 + 8 * i) >> 12 & 15, v = type ? *link_ctrl(0x2800 + 8 * i) : 0;
        if ((type == 1 && v & 0x200) || (type == 2 && v & 7) || (type >= 3 && type & 1 && v & 0xff0)) return true;
    }
    return false;
}
static float seconds(void) { static struct timespec a; struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); if (!a.tv_sec) a = t; return (float)(t.tv_sec - a.tv_sec) + (float)(t.tv_nsec - a.tv_nsec) / 1e9f; }

int splash_play(const volatile sig_atomic_t *stop)
{
    if (!wanted()) return -1;
    input_open(); splash_init(SCREEN, GL_HEIGHT); float began = seconds(), t = 0, skipped = -1; unsigned frames = 0; bool ok = start(), quit = false;
    while (ok && t < DURATION && !(skipped >= 0 && t - skipped >= 0.35f)) {
        uint16_t v; splash_frame(t); ok = show_picture(frames++ & 1); v = link_vblanks(); if (!ok || (quit = *stop || input_quit())) break;
        ok = taken(v); t = seconds() - began; if (skipped < 0 && pressed()) skipped = t;
        if (skipped >= 0) skip_dim = sat(1 - (t - skipped) / 0.35f);
    }
    if (ok) ok = clear();
    free(vb); vb = 0; printf("start animation: %u frames in %.1f s%s\n", frames, (double)(seconds() - began), skipped >= 0 ? ", skipped" : "");
    if (quit) return 0;
    return link_session() ? -1 : 75;
}
